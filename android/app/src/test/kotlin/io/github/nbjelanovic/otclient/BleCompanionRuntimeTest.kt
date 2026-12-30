package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus

import io.github.nbjelanovic.otprotocol.*

import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import io.github.nbjelanovic.otprotocol.COMPANION_MINIMUM_ATT_MTU
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimOutcome
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimResult
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimState
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimStatus
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationCorrelation
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationDenyReason
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationProtocolInfoCodec
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationPurpose
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationWireCodec
import io.github.nbjelanovic.otprotocol.CompanionActionDisposition
import io.github.nbjelanovic.otprotocol.CompanionActionKind
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import io.github.nbjelanovic.otprotocol.CompanionActionRejectReason
import io.github.nbjelanovic.otprotocol.CompanionActionResult
import io.github.nbjelanovic.otprotocol.CompanionFragment
import io.github.nbjelanovic.otprotocol.CompanionFrameKind
import io.github.nbjelanovic.otprotocol.CompanionGnssState
import io.github.nbjelanovic.otprotocol.CompanionPositionSharingState
import io.github.nbjelanovic.otprotocol.CompanionPowerState
import io.github.nbjelanovic.otprotocol.CompanionProtocolCodec
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.CompanionRadioState
import io.github.nbjelanovic.otprotocol.CompanionSemanticCodec
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import io.github.nbjelanovic.otprotocol.CompanionPairingResult
import io.github.nbjelanovic.otprotocol.CompanionPairingState
import io.github.nbjelanovic.otprotocol.CompanionPairingReason
import io.github.nbjelanovic.otprotocol.CompanionPairingStatusSnapshot
import io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame
import io.github.nbjelanovic.otprotocol.CompanionRegionPayload
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertNotNull
import kotlin.test.assertFailsWith
import kotlin.test.assertNotSame
import kotlin.test.assertNotEquals
import kotlin.test.assertSame
import kotlin.test.assertTrue

class BleCompanionRuntimeTest {
    @Test
    fun gattContractIdentifiersAreExactAndBrandNeutral() {
        assertEquals("5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d0", CompanionGattV0Contract.SERVICE_UUID)
        assertEquals(
            "5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d1",
            CompanionGattV0Contract.PAIRABLE_ADVERTISING_UUID,
        )
        assertEquals("5e0f2a01-7c6b-4ea3-a210-0c4f1f43b7d0", CompanionGattV0Contract.PROTOCOL_INFO_UUID)
        assertEquals("5e0f2a02-7c6b-4ea3-a210-0c4f1f43b7d0", CompanionGattV0Contract.COMMAND_UUID)
        assertEquals("5e0f2a03-7c6b-4ea3-a210-0c4f1f43b7d0", CompanionGattV0Contract.STREAM_UUID)
        assertTrue(
            listOf(
                CompanionGattV0Contract.SERVICE_UUID,
                CompanionGattV0Contract.PAIRABLE_ADVERTISING_UUID,
                CompanionGattV0Contract.PROTOCOL_INFO_UUID,
                CompanionGattV0Contract.COMMAND_UUID,
                CompanionGattV0Contract.STREAM_UUID,
            ).none { it.contains("trail", ignoreCase = true) || it.contains("limited", ignoreCase = true) },
        )
    }

    @Test
    fun productionDefaultIsBlockedBeforeScanAndCannotCreateAuthority() {
        val runtime = BleCompanionRuntime(DisabledAndroidBluetoothFacade(), TestRuntimeScheduler())
        runtime.onLifecycleStart()
        runtime.requestScan()

        assertEquals(
            BleRuntimeBlock.ADAPTER_IMPLEMENTATION_MISSING,
            assertIs<BleRuntimeState.Blocked>(runtime.state).reason,
        )
        assertFalse(runtime.submitAction(quickStatus()))
    }

    @Test
    fun blockedOwnerRetryRechecksBluetoothAndUsesOneBoundedReturningScan() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        runtime.onLifecycleStart()
        assertEquals(BleRuntimeBlock.BLUETOOTH_DISABLED,
            assertIs<BleRuntimeState.Blocked>(runtime.state).reason)
        assertTrue(facade.scans.isEmpty())

        runtime.retryDiscovery()
        assertEquals(BleRuntimeBlock.BLUETOOTH_DISABLED,
            assertIs<BleRuntimeState.Blocked>(runtime.state).reason)
        assertTrue(facade.returningOwnerScans.isEmpty())

        facade.preflight = BlePreflight()
        runtime.retryDiscovery()
        assertIs<BleRuntimeState.FindingReturningOwner>(runtime.state)
        assertEquals(1, facade.returningOwnerScans.size)
        val retryScan = facade.returningOwnerScans.last()
        assertTrue(retryScan.started)
        runtime.retryDiscovery()
        assertEquals(1, facade.returningOwnerScans.size)
        assertTrue(facade.scans.isEmpty(), "retry must not enter the D1 setup scan")

        retryScan.emit(BleScanEvent.Complete)
        assertTrue(retryScan.closed)
        assertIs<BleRuntimeState.Idle>(runtime.state)
        assertTrue(facade.connections.isEmpty())
    }

    @Test
    fun blockedOwnerRetryWithDeniedPermissionDoesNotStartAnotherScan() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        runtime.onLifecycleStart()
        facade.preflight = BlePreflight(BleRuntimeBlock.SCAN_PERMISSION_MISSING)
        runtime.retryDiscovery()
        assertEquals(BleRuntimeBlock.SCAN_PERMISSION_MISSING,
            assertIs<BleRuntimeState.Blocked>(runtime.state).reason)
        assertTrue(facade.returningOwnerScans.isEmpty())
        assertTrue(facade.scans.isEmpty())
    }

    @Test
    fun blockedAddDeviceRetryKeepsTheD1SetupScanRoute() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
        facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        runtime.requestScan()
        facade.preflight = BlePreflight()

        runtime.retryDiscovery()

        assertIs<BleRuntimeState.Scanning>(runtime.state)
        assertEquals(1, facade.scans.size)
        assertEquals(1, facade.returningOwnerScans.size)
        runtime.retryDiscovery()
        assertEquals(1, facade.scans.size)
        runtime.onLifecycleStop()
        assertTrue(facade.scans.single().closed)
    }

    @Test
    fun oneReturningOwnerCandidateReconnectsThroughFreshProtectedClaimWithoutAnotherPin() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())

        runtime.onLifecycleStart()
        val returningScan = facade.returningOwnerScans.single()
        assertTrue(returningScan.started)
        assertIs<BleRuntimeState.FindingReturningOwner>(runtime.state)

        returningScan.emit(BleScanEvent.Candidate(CANDIDATE))
        assertTrue(facade.connections.isEmpty())
        returningScan.emit(BleScanEvent.Complete)

        val gatt = facade.connections.single()
        assertEquals(CANDIDATE.endpointToken, gatt.endpointToken)
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, gatt.purpose)
        assertIs<BleRuntimeState.Connecting>(runtime.state)
        gatt.emit(BleGattEvent.ProfileReady)
        assertEquals(1, gatt.protocolInfoReads)
        assertPhase(runtime, BleNegotiationPhase.PROTOCOL_INFO)

        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        assertEquals(listOf(COMPANION_MINIMUM_ATT_MTU), gatt.requestedMtus)
        assertPhase(runtime, BleNegotiationPhase.ATT_MTU)
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        assertEquals(1, gatt.streamSubscriptions)
        assertPhase(runtime, BleNegotiationPhase.STREAM_SUBSCRIPTION)
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        assertPhase(runtime, BleNegotiationPhase.AUTHORIZATION_CLAIM)
        assertEquals(1, gatt.commands.size)
        assertEquals(
            CompanionFrameKind.AUTHORIZATION_CLAIM_START,
            CompanionProtocolCodec.decodeFragment(gatt.commands.single()).value?.kind,
        )
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(17)))
        assertPhase(runtime, BleNegotiationPhase.PROTOCOL_INFO)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(protocolInfoBytes()))
        assertPhase(runtime, BleNegotiationPhase.INITIAL_SNAPSHOT)
        assertEquals(2, gatt.commands.size)
        gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(sessionNonce = 17, eventId = 1)))

        val ready = assertIs<BleRuntimeState.Ready>(runtime.state)
        assertEquals(CANDIDATE, ready.session.companion)
        assertEquals(17, ready.session.sessionNonce)
    }

    @Test
    fun returningOwnerDiscoveryWaitsForCompletionAndFailsClosedOnAmbiguity() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        val returningScan = facade.returningOwnerScans.single()

        returningScan.emit(BleScanEvent.Candidate(CANDIDATE))
        assertTrue(facade.connections.isEmpty())
        returningScan.emit(
            BleScanEvent.Candidate(BleDiscoveredCompanion("second-authorized", "Authorized device 2")),
        )

        assertTrue(returningScan.closed)
        assertEquals(
            BleRuntimeFailure.RETURNING_OWNER_AMBIGUOUS,
            assertIs<BleRuntimeState.Failed>(runtime.state).reason,
        )
        assertTrue(facade.connections.isEmpty())
        returningScan.emit(BleScanEvent.Complete)
        assertIs<BleRuntimeState.Failed>(runtime.state)
    }

    @Test
    fun returningOwnerNoMatchReturnsIdleAndWrongOwnerProtectedReadCannotReachReady() {
        run {
            val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
            val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
            runtime.onLifecycleStart()
            facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
            assertIs<BleRuntimeState.Idle>(runtime.state)
            assertTrue(facade.connections.isEmpty())
        }
        run {
            val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
            val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
            runtime.onLifecycleStart()
            facade.returningOwnerScans.single().apply {
                emit(BleScanEvent.Candidate(CANDIDATE))
                emit(BleScanEvent.Complete)
            }
            val gatt = facade.connections.single()
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
            assertEquals(
                BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE,
                assertIs<BleRuntimeState.Failed>(runtime.state).reason,
            )
            assertTrue(gatt.closed)
        }
    }

    @Test
    fun returningOwnerNullConnectionFailsWithoutRetry() {
        val scheduler = TestRuntimeScheduler()
        val facade = TestBluetoothFacade(
            connectionCreationSupported = false,
            returningOwnerScanSupported = true,
        )
        val runtime = BleCompanionRuntime(facade, scheduler)

        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }

        val failed = assertIs<BleRuntimeState.Failed>(runtime.state)
        assertEquals(BleRuntimeFailure.CONNECTION_START_FAILED, failed.reason)
        assertEquals(BleConnectionDiagnostic.LEASE_UNAVAILABLE, failed.connectionDiagnostic)
        assertTrue(facade.connections.isEmpty())
        assertFalse(scheduler.hasOpenTimers())
    }

    @Test
    fun returningOwnerStartFailureSchedulesBoundedRetry() {
        val scheduler = TestRuntimeScheduler()
        val facade = TestBluetoothFacade(
            gattStartResult = false,
            returningOwnerScanSupported = true,
        )
        val runtime = BleCompanionRuntime(facade, scheduler)

        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }

        val first = facade.connections.single()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, first.purpose)
        assertTrue(first.started)
        assertTrue(first.closed)
        val firstRetry = assertIs<BleRuntimeState.Reconnecting>(runtime.state)
        assertEquals(1, firstRetry.attempt)
        assertEquals(BleConnectionDiagnostic.START_REJECTED, firstRetry.connectionDiagnostic)
        assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })
        assertEquals(1_000L, scheduler.nextOpen().delayMillis)

        scheduler.runNext()
        assertEquals(2, facade.connections.size)
        assertTrue(facade.connections.last().closed)
        val secondRetry = assertIs<BleRuntimeState.Reconnecting>(runtime.state)
        assertEquals(2, secondRetry.attempt)
        assertEquals(BleConnectionDiagnostic.START_REJECTED, secondRetry.connectionDiagnostic)
        assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })
        assertEquals(2_000L, scheduler.nextOpen().delayMillis)
    }

    @Test
    fun returningOwnerEarlyDisconnectCancelsProfileTimerAndSchedulesRetry() {
        val scheduler = TestRuntimeScheduler()
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, scheduler)

        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }
        val first = facade.connections.single()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, first.purpose)
        assertIs<BleRuntimeState.Connecting>(runtime.state)
        assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })

        first.emit(BleGattEvent.Disconnected)

        assertTrue(first.closed)
        val retry = assertIs<BleRuntimeState.Reconnecting>(runtime.state)
        assertEquals(1, retry.attempt)
        assertEquals(BleConnectionDiagnostic.DISCONNECTED_BEFORE_PROFILE, retry.connectionDiagnostic)
        assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })
        assertEquals(1_000L, scheduler.nextOpen().delayMillis)

        scheduler.runNext()
        assertEquals(2, facade.connections.size)
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, facade.connections.last().purpose)
        assertEquals(
            BleConnectionDiagnostic.DISCONNECTED_BEFORE_PROFILE,
            assertIs<BleRuntimeState.Reconnecting>(runtime.state).connectionDiagnostic,
        )
    }

    @Test
    fun returningOwnerMissingSubscriptionCallbackClosesTheLeaseBeforeClaim() {
        val scheduler = TestRuntimeScheduler()
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, scheduler)
        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }
        val gatt = facade.connections.single()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        assertPhase(runtime, BleNegotiationPhase.STREAM_SUBSCRIPTION)
        assertEquals(1, gatt.streamSubscriptions)

        val deadline = scheduler.nextOpen()
        assertEquals(NEGOTIATION_STEP_TIMEOUT_MILLIS, deadline.delayMillis)
        deadline.run()
        assertTrue(gatt.closed)
        assertEquals(BleRuntimeFailure.NEGOTIATION_TIMEOUT, assertIs<BleRuntimeState.Failed>(runtime.state).reason)
        gatt.emitStale(BleGattEvent.StreamIndicationsSubscribed)
        assertTrue(gatt.commands.isEmpty())
    }

    @Test
    fun returningOwnerGattFailuresRetainExactIdentityFreeDiagnosticAndExistingPolicy() {
        data class Case(
            val gattFailure: BleGattFailure,
            val diagnostic: BleConnectionDiagnostic,
            val runtimeFailure: BleRuntimeFailure,
            val retries: Boolean,
        )

        val cases = listOf(
            Case(
                BleGattFailure.TRANSIENT_LINK,
                BleConnectionDiagnostic.GATT_TRANSIENT_LINK,
                BleRuntimeFailure.CONNECTION_START_FAILED,
                retries = true,
            ),
            Case(
                BleGattFailure.PERMISSION_REVOKED,
                BleConnectionDiagnostic.GATT_PERMISSION_REVOKED,
                BleRuntimeFailure.CONNECTION_START_FAILED,
                retries = false,
            ),
            Case(
                BleGattFailure.SECURITY_REJECTED,
                BleConnectionDiagnostic.GATT_SECURITY_REJECTED,
                BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
                retries = false,
            ),
            Case(
                BleGattFailure.BOND_REQUIRED,
                BleConnectionDiagnostic.GATT_BOND_REQUIRED,
                BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
                retries = false,
            ),
            Case(
                BleGattFailure.AUTHORIZATION_REJECTED,
                BleConnectionDiagnostic.GATT_AUTHORIZATION_REJECTED,
                BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE,
                retries = false,
            ),
            Case(
                BleGattFailure.PLATFORM_FAILURE,
                BleConnectionDiagnostic.GATT_PLATFORM_FAILURE,
                BleRuntimeFailure.CONNECTION_START_FAILED,
                retries = false,
            ),
        )

        for (case in cases) {
            val scheduler = TestRuntimeScheduler()
            val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
            val runtime = BleCompanionRuntime(facade, scheduler)
            runtime.onLifecycleStart()
            facade.returningOwnerScans.single().apply {
                emit(BleScanEvent.Candidate(CANDIDATE))
                emit(BleScanEvent.Complete)
            }

            facade.connections.single().emit(BleGattEvent.Failed(case.gattFailure))

            if (case.retries) {
                val reconnecting = assertIs<BleRuntimeState.Reconnecting>(runtime.state)
                assertEquals(case.diagnostic, reconnecting.connectionDiagnostic)
                assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })
            } else {
                val failed = assertIs<BleRuntimeState.Failed>(runtime.state)
                assertEquals(case.runtimeFailure, failed.reason)
                assertEquals(case.diagnostic, failed.connectionDiagnostic)
                assertFalse(scheduler.hasOpenTimers())
            }
        }
    }

    // I-443 (2026-12-21 bench): after "Couldn't ask your device to approve this phone" on the saved board, Scan again
    // found nothing (Add Device skips a paired board). It looks for the saved board again.
    @Test
    fun scanAgainAfterTheSavedBoardRefusedApprovalLooksForTheSavedBoard() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val fixture = Fixture(facade = facade)
        val runtime = fixture.runtime
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }
        val failedLease = facade.connections.single()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, failedLease.purpose)
        failedLease.emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertEquals(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE, assertIs<BleRuntimeState.Failed>(runtime.state).reason)

        runtime.requestScan()

        assertIs<BleRuntimeState.FindingReturningOwner>(runtime.state)
        assertTrue(facade.scans.isEmpty(), "not the Add Device scan")
        assertEquals(2, facade.returningOwnerScans.size)
    }

    @Test
    fun scanAgainAfterReturningOwnerLinkFailureFindsTheSameBondedBoard() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val fixture = Fixture(facade = facade)
        val runtime = fixture.runtime
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }
        val failedLease = facade.connections.single()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, failedLease.purpose)
        failedLease.emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        val failure = assertIs<BleRuntimeState.Failed>(runtime.state)
        assertEquals(BleConnectionDiagnostic.GATT_PLATFORM_FAILURE, failure.connectionDiagnostic)
        assertTrue(failedLease.closed)

        // The Scan again button calls this same runtime entry point.
        runtime.requestScan()

        assertIs<BleRuntimeState.FindingReturningOwner>(runtime.state)
        assertTrue(facade.scans.isEmpty())
        assertEquals(2, facade.returningOwnerScans.size)
        facade.returningOwnerScans.last().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            assertEquals(1, facade.connections.size)
            emit(BleScanEvent.Complete)
        }
        val renewed = facade.connections.last()
        assertEquals(2, facade.connections.size)
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, renewed.purpose)
        assertEquals(failedLease.endpointToken, renewed.endpointToken)
        fixture.advanceReturningOwnerToInitialSnapshot(renewed, sessionNonce = 27)
        renewed.emit(BleGattEvent.StreamIndication(snapshotEnvelope(sessionNonce = 27, eventId = 1)))
        assertEquals(CANDIDATE, assertIs<BleRuntimeState.Ready>(runtime.state).session.companion)
        runtime.close()
    }

    @Test
    fun returningOwnerCannotSubstituteInjectedSecurityOrPlainProtocolInfoForProtectedOwnerProof() {
        run {
            val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
            val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
            runtime.onLifecycleStart()
            facade.returningOwnerScans.single().apply {
                emit(BleScanEvent.Candidate(CANDIDATE))
                emit(BleScanEvent.Complete)
            }
            facade.connections.single().emit(BleGattEvent.SecurityEstablished(SECURE_LINK))
            assertEquals(
                BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
                assertIs<BleRuntimeState.Failed>(runtime.state).reason,
            )
        }
        run {
            val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
            val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
            runtime.onLifecycleStart()
            facade.returningOwnerScans.single().apply {
                emit(BleScanEvent.Candidate(CANDIDATE))
                emit(BleScanEvent.Complete)
            }
            facade.connections.single().apply {
                emit(BleGattEvent.ProfileReady)
                emit(BleGattEvent.ProtocolInfoRead(protocolInfoBytes()))
            }
            assertEquals(
                BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
                assertIs<BleRuntimeState.Failed>(runtime.state).reason,
            )
        }
    }

    @Test
    fun scanIsExplicitBoundedAndLifecycleStopReleasesAndInvalidatesIt() {
        val facade = TestBluetoothFacade()
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        runtime.requestScan()
        val scan = facade.scans.single()
        assertTrue(scan.started)

        scan.emit(BleScanEvent.Candidate(CANDIDATE))
        scan.emit(BleScanEvent.Candidate(CANDIDATE.copy(publicLabel = "Updated public label")))
        scan.emit(BleScanEvent.Candidate(BleDiscoveredCompanion("x".repeat(MAX_ENDPOINT_TOKEN_CHARS + 1), "Too long")))
        scan.emit(BleScanEvent.Candidate(BleDiscoveredCompanion("valid-token", "x".repeat(MAX_PUBLIC_LABEL_CHARS + 1))))
        repeat(MAX_DISCOVERED_COMPANIONS + 2) { index ->
            scan.emit(BleScanEvent.Candidate(BleDiscoveredCompanion("candidate-$index", "Candidate $index")))
        }
        val candidates = assertIs<BleRuntimeState.Scanning>(runtime.state).candidates
        assertEquals(MAX_DISCOVERED_COMPANIONS, candidates.size)
        assertEquals("Updated public label", candidates.single { it.endpointToken == CANDIDATE.endpointToken }.publicLabel)

        runtime.onLifecycleStop()
        assertTrue(scan.closed)
        assertIs<BleRuntimeState.Inactive>(runtime.state)
        scan.emit(BleScanEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        assertIs<BleRuntimeState.Inactive>(runtime.state)
    }

    @Test
    fun completedScanIsTruthfulReleasesItsLeaseAndCanRescanWithoutOverlap() {
        val facade = TestBluetoothFacade()
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        runtime.requestScan()
        val first = facade.scans.single()

        first.emit(BleScanEvent.Complete)

        assertTrue(first.closed)
        assertTrue(assertIs<BleRuntimeState.ScanComplete>(runtime.state).candidates.isEmpty())

        runtime.requestScan()
        val second = facade.scans.last()
        assertEquals(2, facade.scans.size)
        assertTrue(second.started)
        assertIs<BleRuntimeState.Scanning>(runtime.state)

        first.emit(BleScanEvent.Candidate(CANDIDATE))
        assertTrue(assertIs<BleRuntimeState.Scanning>(runtime.state).candidates.isEmpty())
        second.emit(BleScanEvent.Candidate(CANDIDATE))
        second.emit(BleScanEvent.Complete)

        assertTrue(second.closed)
        val complete = assertIs<BleRuntimeState.ScanComplete>(runtime.state)
        assertEquals(listOf(CANDIDATE), complete.candidates)
        assertEquals(CANDIDATE, runtime.beginAuthorization(CANDIDATE.endpointToken))
        assertIs<BleRuntimeState.AwaitingAuthorization>(runtime.state)
    }

    @Test
    fun conflictingSetupLabelInvalidatesStaleChoicesAndCannotRegainAuthority() {
        for ((issue, failure) in listOf(
            BleSetupLabelIssue.AMBIGUOUS to BleRuntimeFailure.SETUP_LABEL_AMBIGUOUS,
            BleSetupLabelIssue.CHANGED to BleRuntimeFailure.SETUP_LABEL_CHANGED,
        )) {
            val facade = TestBluetoothFacade()
            val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
            runtime.onLifecycleStart()
            runtime.requestScan()
            val scan = facade.scans.single()
            val candidate = CANDIDATE.copy(publicLabel = "Trail-7K3P9Q")
            scan.emit(BleScanEvent.Candidate(candidate))
            scan.emit(BleScanEvent.Failed(BleGattFailure.PLATFORM_FAILURE, issue))
            assertTrue(scan.closed)
            assertEquals(failure, assertIs<BleRuntimeState.Failed>(runtime.state).reason)
            assertNull(runtime.beginAuthorization(candidate.endpointToken))
            scan.emit(BleScanEvent.Candidate(candidate))
            scan.emit(BleScanEvent.Complete)
            assertEquals(failure, assertIs<BleRuntimeState.Failed>(runtime.state).reason)
            assertTrue(facade.connections.isEmpty())
            runtime.requestScan()
            scan.emit(BleScanEvent.Candidate(candidate))
            assertTrue(assertIs<BleRuntimeState.Scanning>(runtime.state).candidates.isEmpty())
            assertNull(runtime.beginAuthorization(candidate.endpointToken))
        }
    }

    @Test
    fun selectionMustMatchCurrentScanAndNegotiationRunsInAcceptedOrder() {
        val fixture = Fixture()
        fixture.startScanWithCandidate()
        assertEquals(null, fixture.runtime.beginAuthorization("not-discovered"))
        assertEquals(0, fixture.facade.connections.size)

        val gatt = fixture.selectAndGatt()
        assertIs<BleRuntimeState.Connecting>(fixture.runtime.state)
        gatt.emit(BleGattEvent.SecurityEstablished(SECURE_LINK))
        assertEquals(listOf(COMPANION_MINIMUM_ATT_MTU), gatt.requestedMtus)
        assertPhase(fixture.runtime, BleNegotiationPhase.ATT_MTU)

        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        assertEquals(1, gatt.protocolInfoReads)
        assertPhase(fixture.runtime, BleNegotiationPhase.PROTOCOL_INFO)

        gatt.emit(BleGattEvent.ProtocolInfoRead(protocolInfoBytes()))
        assertEquals(1, gatt.streamSubscriptions)
        assertPhase(fixture.runtime, BleNegotiationPhase.STREAM_SUBSCRIPTION)

        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        assertPhase(fixture.runtime, BleNegotiationPhase.INITIAL_SNAPSHOT)
        gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(sessionNonce = 7, eventId = 11)))

        val ready = assertIs<BleRuntimeState.Ready>(fixture.runtime.state)
        assertEquals(7, ready.session.sessionNonce)
        assertEquals(9, ready.session.snapshot.revision)
        assertEquals(CANDIDATE, ready.session.companion)
        assertEquals(GroupLocationProvenance.DEVICE_AUTHORITATIVE_SNAPSHOT, ready.session.groupLocation.provenance)
        assertEquals(GroupPositionState.UNAVAILABLE, ready.session.groupLocation.selfPosition.state)
        assertTrue(ready.session.groupLocation.peers.isEmpty())
    }

    @Test
    fun incompleteSecurityLowMtuAndOutOfOrderCallbacksFailClosed() {
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            gatt.emit(BleGattEvent.SecurityEstablished(SECURE_LINK.copy(applicationAuthorized = false)))
            assertEquals(
                BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
            assertTrue(gatt.closed)
        }
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            gatt.emit(BleGattEvent.SecurityEstablished(SECURE_LINK))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU - 1))
            assertEquals(
                BleRuntimeFailure.MTU_NEGOTIATION_FAILED,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            gatt.emit(BleGattEvent.ProtocolInfoRead(protocolInfoBytes()))
            assertEquals(
                BleRuntimeFailure.PROTOCOL_VIOLATION,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
    }

    @Test
    fun incompatibleProtocolInfoAndMalformedInitialSnapshotFailClosed() {
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            fixture.advanceToProtocolInfo(gatt)
            gatt.emit(BleGattEvent.ProtocolInfoRead(protocolInfoBytes(capabilities = 0x03)))
            assertEquals(
                BleRuntimeFailure.PROTOCOL_INFO_FAILED,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            fixture.advanceToProtocolInfo(gatt)
            gatt.emit(
                BleGattEvent.ProtocolInfoRead(
                    protocolInfoBytes(maxFragmentPayloadBytes = 31),
                ),
            )
            assertEquals(
                BleRuntimeFailure.PROTOCOL_INFO_FAILED,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
        run {
            val fixture = Fixture()
            val gatt = fixture.connectGatt()
            fixture.advanceToInitialSnapshot(gatt)
            gatt.emit(BleGattEvent.StreamIndication(byteArrayOf(1, 2, 3)))
            assertEquals(
                BleRuntimeFailure.INITIAL_SNAPSHOT_FAILED,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
    }

    @Test
    fun actionWriteUsesExactSessionAndResultCorrelationWithoutDeliveryClaim() {
        val fixture = Fixture()
        val gatt = fixture.readyGatt(sessionNonce = 17)
        assertFalse(
            fixture.runtime.submitAction(
                CompanionActionRequest(CompanionActionKind.ACKNOWLEDGE_CRITICAL_ALERT),
            ),
        )
        assertIs<BleRuntimeState.Ready>(fixture.runtime.state)
        assertFalse(gatt.closed)
        assertTrue(gatt.commands.isEmpty())
        val request = quickStatus(CompanionQuickStatus.NEED_ASSISTANCE)
        assertTrue(fixture.runtime.submitAction(request))
        assertFalse(fixture.runtime.submitAction(quickStatus()))

        val command = CompanionProtocolCodec.decodeFragment(gatt.commands.single()).value!!
        assertEquals(CompanionFrameKind.ACTION_REQUEST, command.kind)
        assertEquals(17, command.sessionNonce)
        assertEquals(1, command.exchangeId)
        assertEquals(request, CompanionSemanticCodec.decodeActionRequest(command.payload).value)

        val result = CompanionActionResult(
            kind = CompanionActionKind.QUICK_STATUS,
            quickStatus = CompanionQuickStatus.NEED_ASSISTANCE,
            disposition = CompanionActionDisposition.QUEUED,
        )
        gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(17, 1, result)))
        val ready = assertIs<BleRuntimeState.Ready>(fixture.runtime.state)
        assertEquals(CompanionActionDisposition.QUEUED, ready.session.lastActionResult?.disposition)
    }

    @Test
    fun wrongSessionOrActionEchoClosesLeaseWithoutPublishingResult() {
        val fixture = Fixture()
        val gatt = fixture.readyGatt(sessionNonce = 17)
        assertTrue(fixture.runtime.submitAction(quickStatus(CompanionQuickStatus.OK)))
        val wrong = CompanionActionResult(
            kind = CompanionActionKind.QUICK_STATUS,
            quickStatus = CompanionQuickStatus.AVAILABLE_TO_HELP,
            disposition = CompanionActionDisposition.QUEUED,
        )
        gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(18, 1, wrong)))

        assertEquals(
            BleRuntimeFailure.PROTOCOL_VIOLATION,
            assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
        )
        assertTrue(gatt.closed)
    }

    @Test
    fun snapshotsRequireSameSessionAndIncreasingDeviceEventIdentity() {
        val fixture = Fixture()
        val gatt = fixture.readyGatt(sessionNonce = 21, initialEventId = 5)
        gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(21, 6, snapshot(revision = 10))))
        val updated = assertIs<BleRuntimeState.Ready>(fixture.runtime.state).session
        assertEquals(10, updated.snapshot.revision)
        assertEquals(10, updated.groupLocation.sourceSnapshotRevision)
        assertEquals(GroupPositionState.UNAVAILABLE, updated.groupLocation.selfPosition.state)
        gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(21, 6, snapshot(revision = 11))))
        assertEquals(
            BleRuntimeFailure.PROTOCOL_VIOLATION,
            assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
        )
    }

    @Test
    fun reconnectIsBoundedAcceptsBootLocalNonceResetAndIgnoresReleasedLeaseCallbacks() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(scheduler = scheduler, maximumReconnectAttempts = 2)
        val first = fixture.readyGatt(sessionNonce = 31)
        assertEquals(BleConnectionPurpose.INITIAL_AUTHORIZATION, first.purpose)
        first.emit(BleGattEvent.Disconnected)
        assertEquals(1, assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).attempt)
        assertTrue(first.closed)

        scheduler.runNext()
        val second = fixture.facade.connections.last()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, second.purpose)
        first.emit(BleGattEvent.StreamIndication(snapshotEnvelope(99, 99)))
        assertTrue(fixture.runtime.state is BleRuntimeState.Reconnecting)
        fixture.advanceReturningOwnerToInitialSnapshot(second, sessionNonce = 31)
        second.emit(BleGattEvent.StreamIndication(snapshotEnvelope(31, 1)))
        assertEquals(31, assertIs<BleRuntimeState.Ready>(fixture.runtime.state).session.sessionNonce)

        // The phone cannot distinguish a device reboot from a same-valued boot-local nonce.
        second.emit(BleGattEvent.Disconnected)
        scheduler.runNext()
        val third = fixture.facade.connections.last()
        third.emit(BleGattEvent.Failed(BleGattFailure.TRANSIENT_LINK))
        scheduler.runNext()
        val fourth = fixture.facade.connections.last()
        fourth.emit(BleGattEvent.Failed(BleGattFailure.TRANSIENT_LINK))
        val waiting = assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state)
        assertTrue(waiting.periodic)
        assertEquals(BleConnectionDiagnostic.GATT_TRANSIENT_LINK, waiting.connectionDiagnostic)
        assertEquals(15_000L, scheduler.nextOpen().delayMillis)
    }

    @Test
    fun periodicRecoveryWaitsFifteenSecondsRefreshesEndpointAndRequiresFreshSnapshot() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
        fixture.exhaustFastRetries(scheduler)
        val initialScans = fixture.facade.returningOwnerScans.size
        scheduler.advanceBy(14_999)
        assertEquals(initialScans, fixture.facade.returningOwnerScans.size)
        scheduler.advanceBy(1)
        assertEquals(initialScans + 1, fixture.facade.returningOwnerScans.size)
        fixture.facade.returningOwnerScans.last().emit(BleScanEvent.Complete)
        assertTrue(assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).periodic)
        assertEquals(15_000L, scheduler.nextOpen().delayMillis)
        scheduler.advanceBy(15_000)
        val scan = fixture.facade.returningOwnerScans.last()
        val refreshed = CANDIDATE.copy(endpointToken = "fresh-returning-endpoint")
        scan.emit(BleScanEvent.Candidate(refreshed))
        scan.emit(BleScanEvent.Complete)
        val gatt = fixture.facade.connections.last()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, gatt.purpose)
        assertEquals(refreshed, assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).companion)
        fixture.advanceReturningOwnerToInitialSnapshot(gatt, sessionNonce = 73)
        assertFalse(fixture.runtime.state is BleRuntimeState.Ready)
        gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(73, 1)))
        assertIs<BleRuntimeState.Ready>(fixture.runtime.state)
        assertFalse(scheduler.hasOpenTimers())
        gatt.emit(BleGattEvent.Disconnected)
        val fast = assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state)
        assertFalse(fast.periodic)
        assertEquals(1, fast.attempt)
        assertEquals(1_000L, scheduler.nextOpen().delayMillis)
    }

    @Test
    fun repeatedPeriodicFailuresNeverRestartFastBurstOrAccumulateLeases() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
        fixture.exhaustFastRetries(scheduler)
        repeat(100) {
            assertEquals(15_000L, scheduler.nextOpen().delayMillis)
            scheduler.advanceBy(15_000)
            val scan = fixture.facade.returningOwnerScans.last()
            scan.emit(BleScanEvent.Candidate(CANDIDATE))
            scan.emit(BleScanEvent.Complete)
            fixture.facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.TRANSIENT_LINK))
            assertTrue(assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).periodic)
            assertEquals(3, assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).attempt)
            assertEquals(1, scheduler.pending.count { !it.closed && !it.ran })
            assertTrue(fixture.facade.connections.all { it.closed })
        }
    }

    @Test
    fun disconnectStopAndCloseCancelEveryPeriodicPhase() {
        for (phase in 0..2) for (control in 0..2) {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
            fixture.exhaustFastRetries(scheduler)
            if (phase >= 1) scheduler.advanceBy(15_000)
            val scan = fixture.facade.returningOwnerScans.last()
            if (phase == 2) {
                scan.emit(BleScanEvent.Candidate(CANDIDATE))
                scan.emit(BleScanEvent.Complete)
            }
            when (control) {
                0 -> fixture.runtime.disconnect()
                1 -> fixture.runtime.onLifecycleStop()
                else -> fixture.runtime.close()
            }
            val count = fixture.facade.connections.size
            scheduler.advanceBy(120_000)
            scan.emit(BleScanEvent.Candidate(CANDIDATE))
            scan.emit(BleScanEvent.Complete)
            assertEquals(count, fixture.facade.connections.size)
            assertFalse(scheduler.hasOpenTimers())
            assertTrue(fixture.facade.connections.all { it.closed })
        }
    }

    @Test
    fun periodicScanAmbiguityAndBluetoothLossStopRecovery() {
        for (ambiguous in listOf(false, true)) {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
            fixture.exhaustFastRetries(scheduler)
            if (!ambiguous) fixture.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_UNAVAILABLE)
            scheduler.advanceBy(15_000)
            if (ambiguous) {
                val scan = fixture.facade.returningOwnerScans.last()
                scan.emit(BleScanEvent.Candidate(CANDIDATE))
                scan.emit(BleScanEvent.Candidate(CANDIDATE.copy(endpointToken = "another-owner")))
                assertEquals(BleRuntimeFailure.RETURNING_OWNER_AMBIGUOUS, assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason)
            } else assertIs<BleRuntimeState.Blocked>(fixture.runtime.state)
            assertFalse(scheduler.hasOpenTimers())
        }
    }

    @Test
    fun periodicLifecycleResumeRefreshesDiscoveryAndIgnoresPreviousScan() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
        fixture.exhaustFastRetries(scheduler)
        scheduler.advanceBy(15_000)
        val oldScan = fixture.facade.returningOwnerScans.last()
        fixture.runtime.onLifecycleStop()
        val count = fixture.facade.connections.size
        fixture.runtime.onLifecycleStart()
        assertIs<BleRuntimeState.FindingReturningOwner>(fixture.runtime.state)
        assertEquals(count, fixture.facade.connections.size)
        oldScan.emit(BleScanEvent.Candidate(CANDIDATE))
        oldScan.emit(BleScanEvent.Complete)
        assertEquals(count, fixture.facade.connections.size)
        fixture.facade.returningOwnerScans.last().emit(BleScanEvent.Complete)
        assertEquals(15_000L, scheduler.nextOpen().delayMillis)
    }

    @Test
    fun periodicSecurityFailuresAndPendingAuthorizationLossNeverRetry() {
        for (failure in listOf(BleGattFailure.SECURITY_REJECTED, BleGattFailure.PERMISSION_REVOKED,
            BleGattFailure.BOND_REQUIRED, BleGattFailure.AUTHORIZATION_REJECTED, null)) {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
            fixture.exhaustFastRetries(scheduler)
            scheduler.advanceBy(15_000)
            val scan = fixture.facade.returningOwnerScans.last()
            scan.emit(BleScanEvent.Candidate(CANDIDATE))
            scan.emit(BleScanEvent.Complete)
            val gatt = fixture.facade.connections.last()
            if (failure == null) {
                gatt.emit(BleGattEvent.ProfileReady)
                gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(79)))
                gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
                gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
                gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(79)))
                gatt.emit(BleGattEvent.Disconnected)
            } else gatt.emit(BleGattEvent.Failed(failure))
            assertIs<BleRuntimeState.Failed>(fixture.runtime.state)
            assertFalse(scheduler.hasOpenTimers())
        }
    }

    @Test
    fun periodicProfileTimeoutAndTransientScanFailureReturnToSlowCadence() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
        fixture.exhaustFastRetries(scheduler)
        scheduler.advanceBy(15_000)
        fixture.facade.returningOwnerScans.last().emit(BleScanEvent.Failed(BleGattFailure.TRANSIENT_LINK))
        assertEquals(15_000L, scheduler.nextOpen().delayMillis)
        scheduler.advanceBy(15_000)
        val scan = fixture.facade.returningOwnerScans.last()
        scan.emit(BleScanEvent.Candidate(CANDIDATE))
        scan.emit(BleScanEvent.Complete)
        fixture.facade.connections.last().emit(BleGattEvent.GattOpened)
        scheduler.advanceBy(INITIAL_GATT_PROFILE_TIMEOUT_MILLIS)
        assertTrue(assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).periodic)
        assertEquals(15_000L, scheduler.nextOpen().delayMillis)
        assertTrue(fixture.facade.connections.last().closed)
    }

    @Test
    fun lifecycleStopAfterPeriodicAuthorizationPendingRequiresExplicitRetry() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(TestBluetoothFacade(returningOwnerScanSupported = true), scheduler)
        fixture.exhaustFastRetries(scheduler)
        scheduler.advanceBy(15_000)
        val scan = fixture.facade.returningOwnerScans.last()
        scan.emit(BleScanEvent.Candidate(CANDIDATE))
        scan.emit(BleScanEvent.Complete)
        val gatt = fixture.facade.connections.last()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(83)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(83)))
        fixture.runtime.onLifecycleStop()
        val scanCount = fixture.facade.returningOwnerScans.size
        val connectionCount = fixture.facade.connections.size
        repeat(2) {
            fixture.runtime.onLifecycleStart()
            assertEquals(BleRuntimeFailure.AUTHORIZATION_CONNECTION_LOST,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason)
            assertEquals(scanCount, fixture.facade.returningOwnerScans.size)
            assertEquals(connectionCount, fixture.facade.connections.size)
            assertFalse(scheduler.hasOpenTimers())
            if (it == 0) fixture.runtime.onLifecycleStop()
        }
        fixture.runtime.requestScan()
        assertIs<BleRuntimeState.Scanning>(fixture.runtime.state)
    }

    @Test
    fun lifecycleStopCancelsReconnectAndStartReopensRememberedSelection() {
        val scheduler = TestRuntimeScheduler()
        val fixture = Fixture(scheduler = scheduler)
        val first = fixture.readyGatt(sessionNonce = 40)
        first.emit(BleGattEvent.Disconnected)
        val scheduled = scheduler.nextOpen()
        fixture.runtime.onLifecycleStop()
        assertTrue(scheduled.closed)
        assertIs<BleRuntimeState.Inactive>(fixture.runtime.state)
        scheduled.run()
        assertEquals(1, fixture.facade.connections.size)

        fixture.runtime.onLifecycleStart()
        assertEquals(2, fixture.facade.connections.size)
        assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state)
        fixture.runtime.close()
        assertTrue(fixture.facade.connections.last().closed)
        assertIs<BleRuntimeState.Closed>(fixture.runtime.state)
    }

    @Test
    fun requestIdExhaustionNeverWrapsOrWritesSecondAction() {
        val fixture = Fixture(firstRequestId = 0xffff_ffffL)
        val gatt = fixture.readyGatt(sessionNonce = 51)
        val request = quickStatus()
        assertTrue(fixture.runtime.submitAction(request))
        val result = CompanionActionResult(
            kind = CompanionActionKind.QUICK_STATUS,
            quickStatus = CompanionQuickStatus.OK,
            disposition = CompanionActionDisposition.QUEUED,
        )
        gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(51, 0xffff_ffffL, result)))
        assertFalse(fixture.runtime.submitAction(request))
        assertEquals(1, gatt.commands.size)
        assertEquals(1, assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).attempt)
    }

    @Test
    fun negotiationAndActionResultWaitsOwnCancellableBoundedTimeouts() {
        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            fixture.connectGatt()
            val timeout = scheduler.nextOpen()
            assertEquals(INITIAL_GATT_PROFILE_TIMEOUT_MILLIS, timeout.delayMillis)
            timeout.run()
            assertEquals(
                BleRuntimeFailure.NEGOTIATION_TIMEOUT,
                assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason,
            )
        }
        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            val gatt = fixture.readyGatt(sessionNonce = 52)
            assertTrue(fixture.runtime.submitAction(quickStatus()))
            val timeout = scheduler.nextOpen()
            assertEquals(ACTION_RESULT_TIMEOUT_MILLIS, timeout.delayMillis)
            timeout.run()
            assertEquals(1, assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).attempt)
            assertTrue(gatt.closed)
        }
    }

    @Test
    fun duplicateStaleAndLateGattOpenedEventsCannotRenewOrReopenTheTimer() {
        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            val staleGatt = fixture.connectGatt()
            val firstTimer = scheduler.nextOpen()

            staleGatt.emit(BleGattEvent.Disconnected)
            val reconnectTimer = scheduler.nextOpen()
            reconnectTimer.run()
            val currentGatt = fixture.facade.connections.last()
            val currentTimer = scheduler.nextOpen()

            staleGatt.emit(BleGattEvent.GattOpened)
            currentGatt.emit(BleGattEvent.GattOpened)
            assertTrue(currentTimer === scheduler.nextOpen())
            assertEquals(INITIAL_GATT_PROFILE_TIMEOUT_MILLIS, currentTimer.delayMillis)
            assertFalse(currentGatt.closed)
            assertTrue(firstTimer.closed)
        }

        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            val gatt = fixture.connectGatt()
            val timer = scheduler.nextOpen()

            fixture.runtime.onLifecycleStop()
            assertTrue(timer.closed)
            gatt.emit(BleGattEvent.GattOpened)
            assertFalse(scheduler.hasOpenTimers())
            assertIs<BleRuntimeState.Inactive>(fixture.runtime.state)
        }
    }

    @Test
    fun phaseAdvanceValidResultAndLifecycleStopCancelAndSuppressTheirTimers() {
        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            val gatt = fixture.connectGatt()
            val securityTimeout = scheduler.nextOpen()
            gatt.emit(BleGattEvent.SecurityEstablished(SECURE_LINK))
            assertTrue(securityTimeout.closed)
            securityTimeout.run()
            assertPhase(fixture.runtime, BleNegotiationPhase.ATT_MTU)

            val mtuTimeout = scheduler.nextOpen()
            fixture.runtime.onLifecycleStop()
            assertTrue(mtuTimeout.closed)
            mtuTimeout.run()
            assertIs<BleRuntimeState.Inactive>(fixture.runtime.state)
        }
        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            val gatt = fixture.readyGatt(sessionNonce = 53)
            assertTrue(fixture.runtime.submitAction(quickStatus()))
            val actionTimeout = scheduler.nextOpen()
            val result = CompanionActionResult(
                kind = CompanionActionKind.QUICK_STATUS,
                quickStatus = CompanionQuickStatus.OK,
                disposition = CompanionActionDisposition.QUEUED,
            )
            gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(53, 1, result)))
            assertTrue(actionTimeout.closed)
            val accepted = fixture.runtime.state
            actionTimeout.run()
            assertEquals(accepted, fixture.runtime.state)
        }
    }

    @Test
    fun factoryResetHasDedicatedReadyOnlyApiAndExactOta0Payload() {
        val fixture = Fixture()
        val gatt = fixture.readyGatt(sessionNonce = 71)
        val reset = CompanionActionRequest(CompanionActionKind.FACTORY_RESET)

        assertFalse(fixture.runtime.submitAction(reset))
        assertTrue(fixture.runtime.submitFactoryReset())
        assertIs<BleRuntimeState.FactoryResetRequesting>(fixture.runtime.state)

        val fragment = CompanionProtocolCodec.decodeFragment(gatt.commands.last()).value!!
        assertEquals(CompanionFrameKind.ACTION_REQUEST, fragment.kind)
        assertEquals(71, fragment.sessionNonce)
        assertEquals(1, fragment.exchangeId)
        val decoded = CompanionSemanticCodec.decodeActionRequest(fragment.payload).value!!
        assertEquals(CompanionActionKind.FACTORY_RESET, decoded.kind)
        assertEquals(RESET_RECEIPT, decoded.factoryResetReceipt)
        assertEquals(5, fragment.payload[6].toInt())
        assertEquals(0, fragment.payload[7].toInt())
        assertContentEquals(
            byteArrayOf(0x88.toByte(), 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11),
            fragment.payload.sliceArray(8 until 16),
        )
        assertTrue(fragment.payload.sliceArray(16 until fragment.payload.size).all { it.toInt() == 0 })
        assertTrue(fixture.facade.resetVerificationScans.isEmpty())
    }

    @Test
    fun admittedFactoryResetNeedsExactReceiptD1BeforeLocalRecordClears() {
        val facade = TestBluetoothFacade()
        facade.factoryResetCleanupResult = FactoryResetLocalCleanupResult.SYSTEM_BOND_REMAINS
        val fixture = Fixture(facade = facade)
        val gatt = fixture.readyGatt(sessionNonce = 72)

        assertTrue(fixture.runtime.submitFactoryReset())
        val admitted = CompanionActionResult(
            kind = CompanionActionKind.FACTORY_RESET,
            factoryResetReceipt = RESET_RECEIPT,
            disposition = CompanionActionDisposition.ADMITTED,
        )
        gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(72, 1, admitted)))
        assertIs<BleRuntimeState.FactoryResetErasing>(fixture.runtime.state)
        assertTrue(facade.factoryResetCleanupReceipts.isEmpty())

        gatt.emit(BleGattEvent.Disconnected)
        val verification = facade.resetVerificationScans.single()
        assertTrue(verification.started)
        assertIs<BleRuntimeState.FactoryResetVerifying>(fixture.runtime.state)

        verification.emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT + 1uL))
        val wrong = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
        assertEquals(FactoryResetNotVerifiedReason.WRONG_DEVICE_OBSERVED, wrong.reason)
        assertTrue(wrong.canRetryVerification)
        assertTrue(facade.factoryResetCleanupReceipts.isEmpty())

        assertTrue(fixture.runtime.retryFactoryResetVerification())
        facade.resetVerificationScans.last().emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT))
        val complete = assertIs<BleRuntimeState.FactoryResetComplete>(fixture.runtime.state)
        assertTrue(complete.systemBondRemovalRequired)
        assertEquals(listOf(RESET_RECEIPT), facade.factoryResetCleanupReceipts)
    }

    @Test
    fun factoryResetDisconnectTimeoutAndRejectionNeverReportSuccessOrDiscardRecord() {
        run {
            val fixture = Fixture()
            val gatt = fixture.readyGatt(sessionNonce = 72)
            gatt.writeResult = false
            assertFalse(fixture.runtime.submitFactoryReset())

            val uncertain = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
            assertEquals(FactoryResetNotVerifiedReason.REQUEST_WRITE_UNCERTAIN, uncertain.reason)
            assertTrue(uncertain.canRetryVerification)
            assertTrue(fixture.runtime.retryFactoryResetVerification())
            assertTrue(fixture.facade.resetVerificationScans.single().started)
            assertTrue(fixture.facade.factoryResetCleanupReceipts.isEmpty())
        }

        run {
            val fixture = Fixture()
            val gatt = fixture.readyGatt(sessionNonce = 73)
            assertTrue(fixture.runtime.submitFactoryReset())
            gatt.emit(BleGattEvent.Disconnected)

            val failed = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
            assertEquals(FactoryResetNotVerifiedReason.CONNECTION_LOST_BEFORE_ACCEPTANCE, failed.reason)
            assertTrue(failed.canRetryVerification)
            assertTrue(fixture.facade.factoryResetCleanupReceipts.isEmpty())

            assertTrue(fixture.runtime.retryFactoryResetVerification())
            assertTrue(fixture.facade.resetVerificationScans.single().started)
        }

        run {
            val scheduler = TestRuntimeScheduler()
            val fixture = Fixture(scheduler = scheduler)
            fixture.readyGatt(sessionNonce = 74)
            assertTrue(fixture.runtime.submitFactoryReset())
            scheduler.nextOpen().run()
            val timeout = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
            assertEquals(FactoryResetNotVerifiedReason.RESPONSE_TIMEOUT, timeout.reason)
            assertTrue(timeout.canRetryVerification)
            assertTrue(fixture.runtime.retryFactoryResetVerification())
            assertTrue(fixture.facade.resetVerificationScans.single().started)
            assertTrue(fixture.facade.factoryResetCleanupReceipts.isEmpty())
        }

        run {
            val fixture = Fixture()
            val gatt = fixture.readyGatt(sessionNonce = 75)
            assertTrue(fixture.runtime.submitFactoryReset())
            val rejected = CompanionActionResult(
                kind = CompanionActionKind.FACTORY_RESET,
                factoryResetReceipt = RESET_RECEIPT,
                disposition = CompanionActionDisposition.REJECTED,
                rejectReason = io.github.nbjelanovic.otprotocol.CompanionActionRejectReason.POLICY_DENIED,
            )
            gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(75, 1, rejected)))
            val state = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
            assertEquals(FactoryResetNotVerifiedReason.REQUEST_REJECTED, state.reason)
            assertFalse(state.canRetryVerification)
            assertFalse(fixture.runtime.retryFactoryResetVerification())
            assertEquals(null, fixture.facade.pendingFactoryResetReceipt)
            assertTrue(fixture.facade.factoryResetCleanupReceipts.isEmpty())
        }
    }

    @Test
    fun admittedFactoryResetVerificationTimeoutRetainsExactTargetAndCanRetry() {
        val facade = TestBluetoothFacade()
        val fixture = Fixture(facade = facade)
        val gatt = fixture.readyGatt(sessionNonce = 76)
        assertTrue(fixture.runtime.submitFactoryReset())
        gatt.emit(
            BleGattEvent.StreamIndication(
                actionResultEnvelope(
                    76,
                    1,
                    CompanionActionResult(
                        kind = CompanionActionKind.FACTORY_RESET,
                        factoryResetReceipt = RESET_RECEIPT,
                        disposition = CompanionActionDisposition.ADMITTED,
                    ),
                ),
            ),
        )
        gatt.emit(BleGattEvent.Disconnected)
        facade.resetVerificationScans.single().emit(BleScanEvent.Complete)

        val notVerified = assertIs<BleRuntimeState.FactoryResetNotVerified>(fixture.runtime.state)
        assertEquals(FactoryResetNotVerifiedReason.VERIFICATION_TIMEOUT, notVerified.reason)
        assertTrue(notVerified.canRetryVerification)
        assertTrue(facade.factoryResetCleanupReceipts.isEmpty())

        fixture.runtime.onLifecycleStop()
        fixture.runtime.onLifecycleStart()
        assertEquals(2, facade.resetVerificationScans.size)
        assertTrue(facade.resetVerificationScans.last().started)
    }

    @Test
    fun pendingReceiptRecoversWithoutPersistedDeviceIdentityAfterRuntimeRestart() {
        val facade = TestBluetoothFacade().apply {
            pendingFactoryResetReceipt = RESET_RECEIPT
        }
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())

        runtime.onLifecycleStart()

        assertIs<BleRuntimeState.FactoryResetVerifying>(runtime.state)
        assertTrue(facade.connections.isEmpty())
        assertTrue(facade.scans.isEmpty())
        val verification = facade.resetVerificationScans.single()
        assertTrue(verification.started)

        verification.emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT))
        val complete = assertIs<BleRuntimeState.FactoryResetComplete>(runtime.state)
        assertFalse(complete.systemBondRemovalRequired)
        assertEquals(listOf(RESET_RECEIPT), facade.factoryResetCleanupReceipts)
        assertEquals(null, facade.pendingFactoryResetReceipt)
    }

    @Test
    fun verifiedResetRestartSkipsOwnedDiscoveryAndFreshReadyRestoresNormalRecovery() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true).apply {
            pendingFactoryResetReceipt = RESET_RECEIPT
        }
        val first = BleCompanionRuntime(facade, TestRuntimeScheduler())
        first.onLifecycleStart()
        facade.resetVerificationScans.single().emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT))
        assertIs<BleRuntimeState.FactoryResetComplete>(first.state)
        first.close()
        val second = Fixture(facade = facade)
        assertIs<BleRuntimeState.Idle>(second.runtime.state)
        assertTrue(facade.returningOwnerScans.isEmpty())
        assertTrue(facade.connections.isEmpty())
        second.readyGatt(77)
        assertFalse(facade.freshSetupRequired)
        second.runtime.close()
        val third = BleCompanionRuntime(facade, TestRuntimeScheduler())
        third.onLifecycleStart()
        assertEquals(1, facade.returningOwnerScans.size)
    }
    @Test
    fun pendingResetVerificationWinsOverFreshSetupMarker() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true).apply {
            freshSetupRequired = true
            pendingFactoryResetReceipt = RESET_RECEIPT
        }
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        assertIs<BleRuntimeState.FactoryResetVerifying>(runtime.state)
        assertTrue(facade.returningOwnerScans.isEmpty())
        facade.resetVerificationScans.single().emit(BleScanEvent.Complete)
        assertIs<BleRuntimeState.FactoryResetNotVerified>(runtime.state)
        assertTrue(facade.freshSetupRequired)
    }

    @Test
    fun observerCannotReenterAndOrphanScanOrGattLeasesDuringPublication() {
        val facade = TestBluetoothFacade()
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        var scanCancellationAttempted = false
        runtime.observe { state ->
            if (state is BleRuntimeState.Scanning && !scanCancellationAttempted) {
                scanCancellationAttempted = true
                runtime.disconnect()
                runtime.close()
                facade.scans.single().emit(
                    BleScanEvent.Candidate(BleDiscoveredCompanion("reentrant", "Reentrant")),
                )
            }
        }
        runtime.requestScan()
        val scan = facade.scans.single()
        assertTrue(scanCancellationAttempted)
        assertFalse(scan.started)
        assertTrue(scan.closed)
        assertIs<BleRuntimeState.Closed>(runtime.state)

        val connectionFacade = TestBluetoothFacade()
        val connectionRuntime = BleCompanionRuntime(connectionFacade, TestRuntimeScheduler())
        connectionRuntime.onLifecycleStart()
        connectionRuntime.requestScan()
        val connectionScan = connectionFacade.scans.single()
        connectionScan.emit(BleScanEvent.Candidate(CANDIDATE))
        var connectionCancellationAttempted = false
        connectionRuntime.observe { state ->
            if (state is BleRuntimeState.Connecting && !connectionCancellationAttempted) {
                connectionCancellationAttempted = true
                connectionRuntime.disconnect()
                connectionRuntime.close()
            }
        }
        assertEquals(CANDIDATE, connectionRuntime.beginAuthorization(CANDIDATE.endpointToken))
        assertTrue(connectionRuntime.authorizationAccepted(CANDIDATE.endpointToken))
        val gatt = connectionFacade.connections.single()
        assertTrue(connectionCancellationAttempted)
        assertFalse(gatt.started)
        assertTrue(gatt.closed)
        assertIs<BleRuntimeState.Closed>(connectionRuntime.state)
    }

    @Test
    fun AndroidLifecycleBindingStartsStopsAndDestroysRuntime() {
        val facade = TestBluetoothFacade()
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        val owner = TestLifecycleOwner()
        BleCompanionLifecycleBinding(owner.lifecycle, runtime)

        owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_CREATE)
        owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_START)
        assertIs<BleRuntimeState.Idle>(runtime.state)
        runtime.requestScan()
        val scan = facade.scans.single()
        owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_STOP)
        assertTrue(scan.closed)
        assertIs<BleRuntimeState.Inactive>(runtime.state)
        owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_DESTROY)
        assertIs<BleRuntimeState.Closed>(runtime.state)
    }

    @Test
    fun facadeCallbacksMustRunOnTheCreationThreadAndCannotAdvanceStateOtherwise() {
        val facade = TestBluetoothFacade()
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        runtime.onLifecycleStart()
        runtime.requestScan()
        val scan = facade.scans.single()
        var callbackFailure: Throwable? = null
        Thread {
            try {
                scan.emit(BleScanEvent.Candidate(CANDIDATE))
            } catch (failure: Throwable) {
                callbackFailure = failure
            }
        }.also { thread ->
            thread.start()
            thread.join()
        }

        assertIs<IllegalStateException>(callbackFailure)
        assertTrue(assertIs<BleRuntimeState.Scanning>(runtime.state).candidates.isEmpty())
        runtime.onLifecycleStop()
        assertTrue(scan.closed)
    }

    @Test
    fun synchronousTerminalBondStartFailureCannotScheduleAutomaticRetry() {
        val cases = listOf(
            BleGattFailure.BOND_REQUIRED to BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,
            BleGattFailure.PERMISSION_REVOKED to BleRuntimeFailure.CONNECTION_START_FAILED,
        )
        for ((gattFailure, runtimeFailure) in cases) {
            val scheduler = TestRuntimeScheduler()
            val facade = TestBluetoothFacade(
                gattStartEvent = BleGattEvent.Failed(gattFailure),
                gattStartResult = false,
            )
            val runtime = BleCompanionRuntime(facade, scheduler)
            runtime.onLifecycleStart()
            runtime.requestScan()
            facade.scans.single().emit(BleScanEvent.Candidate(CANDIDATE))
            assertEquals(CANDIDATE, runtime.beginAuthorization(CANDIDATE.endpointToken))
            assertTrue(runtime.authorizationAccepted(CANDIDATE.endpointToken))

            assertEquals(runtimeFailure, assertIs<BleRuntimeState.Failed>(runtime.state).reason)
            assertEquals(1, facade.connections.size)
            assertTrue(facade.connections.single().closed)
            assertTrue(scheduler.pending.none { !it.closed && !it.ran })
        }
    }

    @Test
    fun protectedPostClaimConfigurationProfileReachesReadyAndUsesSharedNameTimeLane() {
        val facade=TestBluetoothFacade(returningOwnerScanSupported=true,enforceOperationGate=true)
        val scheduler=TestRuntimeScheduler()
        val runtime=BleCompanionRuntime(facade,scheduler)
        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().emit(BleScanEvent.Candidate(CANDIDATE))
        facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
        val gatt=facade.connections.single()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(17)))
        assertPhase(runtime,BleNegotiationPhase.PROTOCOL_INFO)
        val codec=io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(checkNotNull(codec.encodeInfo(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo(0xef)))))
        assertPhase(runtime,BleNegotiationPhase.INITIAL_SNAPSHOT)
        val request=checkNotNull(codec.decodeFrame(gatt.commands.last()))
        assertEquals(1,request.kind)
        val payload=checkNotNull(CompanionProtocolCodec.decodeFragment(snapshotEnvelope(17,1)).value).payload
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x81,17u,request.exchangeId,payload)))))
        assertTrue(assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.available)
        assertFalse(runtime.readDeviceName()) // Initial protected name read is already in flight.
        val read=checkNotNull(codec.decodeFrame(gatt.commands.last()));assertEquals(4,read.kind)
        assertFalse(runtime.submitAction(quickStatus()))
        val namePayload=checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x86,17u,read.exchangeId,namePayload)))))
        assertEquals(0uL,assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.nameRevision)
        assertFalse(runtime.readDeviceName()) // Automatic clock sync follows the name result.
        val time=checkNotNull(codec.decodeFrame(gatt.commands.last()));assertEquals(read.exchangeId+1u,time.exchangeId)
        val challenge=checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(2,challenge=12u)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x87,17u,time.exchangeId,challenge)))))
        val sample=checkNotNull(codec.decodeFrame(gatt.commands.last()));assertEquals(time.exchangeId+1u,sample.exchangeId)
        val result=checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(4,challenge=12u)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x87,17u,sample.exchangeId,result)))))
        assertFalse(assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.busy)
        runtime.disconnect();assertFalse(runtime.readDeviceName())
    }

    @Test
    fun protectedRegionProfileUsesActualGateAndAllSharedOperations() {
        val facade=TestBluetoothFacade(returningOwnerScanSupported=true,enforceOperationGate=true)
        val scheduler=TestRuntimeScheduler()
        val runtime=BleCompanionRuntime(facade,scheduler)
        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().emit(BleScanEvent.Candidate(CANDIDATE))
        facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
        val gatt=facade.connections.single()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(17)))
        assertPhase(runtime,BleNegotiationPhase.PROTOCOL_INFO)
        val codec=io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(checkNotNull(codec.encodeInfo(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo(0xff,minorVersion=3)))))
        assertPhase(runtime,BleNegotiationPhase.INITIAL_SNAPSHOT)
        val request=checkNotNull(codec.decodeFrame(gatt.commands.last(),3))
        assertEquals(1,request.kind)
        val payload=checkNotNull(CompanionProtocolCodec.decodeFragment(snapshotEnvelope(17,1)).value).payload
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x81,17u,request.exchangeId,payload,3)))))
        assertTrue(assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.available)
        assertFalse(runtime.readDeviceName()) // Initial protected name read is already in flight.
        val read=checkNotNull(codec.decodeFrame(gatt.commands.last(),3));assertEquals(4,read.kind)
        assertFalse(runtime.submitAction(quickStatus()))
        val namePayload=checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x86,17u,read.exchangeId,namePayload,3)))))
        assertEquals(0uL,assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.nameRevision)
        assertFalse(runtime.readDeviceName()) // Automatic clock sync follows the name result.
        val time=checkNotNull(codec.decodeFrame(gatt.commands.last(),3));assertEquals(read.exchangeId+1u,time.exchangeId)
        val challenge=checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(2,challenge=12u)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x87,17u,time.exchangeId,challenge,3)))))
        val sample=checkNotNull(codec.decodeFrame(gatt.commands.last(),3));assertEquals(time.exchangeId+1u,sample.exchangeId)
        val result=checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(4,challenge=12u)))
        gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x87,17u,sample.exchangeId,result,3)))))
        assertFalse(assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.busy)
        val selections=io.github.nbjelanovic.otprotocol.RegionSelectionCatalog.entries
        var revision=0uL
        selections.forEach { selection ->
            assertTrue(runtime.readRadioRegion())
            val regionRead=checkNotNull(codec.decodeFrame(gatt.commands.last(),3))
            assertEquals(6,regionRead.kind)
            assertFalse(runtime.readDeviceName())
            val snapshot=checkNotNull(codec.encodeRegion(io.github.nbjelanovic.otprotocol.CompanionRegionPayload(
                0x81,revision=revision,selectionId=if(revision==0uL) 0 else selection.id-1)))
            gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
                io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x88,17u,regionRead.exchangeId,snapshot,3)))))
            assertTrue(runtime.writeRadioRegion(selection.id))
            val write=checkNotNull(codec.decodeFrame(gatt.commands.last(),3))
            assertEquals(regionRead.exchangeId+1u,write.exchangeId)
            val expected=checkNotNull(codec.decodeRegion(write.payload))
            assertEquals(revision,expected.revision);assertEquals(selection.id,expected.selectionId)
            revision++
            val applied=checkNotNull(codec.encodeRegion(io.github.nbjelanovic.otprotocol.CompanionRegionPayload(
                0x82,revision=revision,selectionId=selection.id)))
            gatt.emit(BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
                io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x88,17u,write.exchangeId,applied,3)))))
            assertEquals(selection.id,assertIs<BleRuntimeState.Ready>(runtime.state).session.configuration.regionSelectionId)
            assertFalse(runtime.writeRadioRegion(selection.id)) // A fresh read is required for each mutation.
        }
        runtime.disconnect();assertFalse(runtime.readRadioRegion());assertFalse(runtime.writeRadioRegion(1))
    }

    @Test
    fun unprotectedPostClaimInfoCannotActivateConfigurationProfile() {
        val facade=TestBluetoothFacade(returningOwnerScanSupported=true)
        val runtime=BleCompanionRuntime(facade,TestRuntimeScheduler())
        runtime.onLifecycleStart()
        facade.returningOwnerScans.single().emit(BleScanEvent.Candidate(CANDIDATE))
        facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
        val gatt=facade.connections.single()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(17)))
        assertPhase(runtime,BleNegotiationPhase.PROTOCOL_INFO)
        gatt.emit(BleGattEvent.ProtocolInfoRead(checkNotNull(io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec.encodeInfo(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo(0xef)))))
        assertIs<BleRuntimeState.Failed>(runtime.state)
        assertTrue(gatt.closed)
        assertFalse(runtime.readDeviceName())
        assertFalse(runtime.synchronizeDisplayTime())
    }

    @Test fun statusRefreshUsesForegroundObservationAndOneProtectedLane() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name(); f.clock()
        val count = f.gatt.commands.size
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(count, f.gatt.commands.size)

        val owner = checkNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        f.scheduler.advanceBy(0)
        val request = f.last()
        assertEquals(1, request.kind)
        assertEquals(f.nonce, request.sessionNonce)
        assertContentEquals(CompanionSemanticCodec.encodeSnapshotRequest(), request.payload)
        assertEquals(count + 1, f.gatt.commands.size)
        assertFalse(f.runtime.readRadioRegion())
        assertFalse(f.runtime.submitAction(CompanionActionRequest(CompanionActionKind.START_POSITION_SHARING)))

        f.now += 500
        val original = f.readySession().snapshot
        val updated = original.copy(revision = original.revision + 1, gnss = CompanionGnssState.CURRENT)
        f.statusReply(updated)
        assertEquals(updated, f.readySession().snapshot)
        assertEquals(f.now, f.readySession().statusReadAtMillis)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(count + 1, f.gatt.commands.size)
        f.scheduler.advanceBy(1)
        assertEquals(count + 2, f.gatt.commands.size)

        observation.close()
        f.statusReply(updated)
        f.scheduler.advanceBy(2 * STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(count + 2, f.gatt.commands.size)
        val resumed = checkNotNull(owner.observe {})
        f.scheduler.advanceBy(0)
        assertEquals(count + 3, f.gatt.commands.size)
        resumed.close()
        owner.close()
    }

    // I-558 (2026-12-27 bench): a save pressed while the app read the device's status was dropped without a word.
    private fun ConfigurationFixture.settings() = readySession().configuration
    private fun ConfigurationFixture.profileReply(kind: Int, revision: ULong, name: String, visible: Boolean = true) =
        respond(0x8a, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionPublicProfilePayload(kind, revision = revision, name = name, visible = visible))))
    private fun ConfigurationFixture.nameReply(kind: io.github.nbjelanovic.otprotocol.CompanionNameKind, revision: ULong, name: String = "") =
        respond(0x86, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(kind, revision, name))))
    private fun ConfigurationFixture.regionReply(kind: Int, revision: ULong, id: Int = 1) =
        respond(0x88, checkNotNull(codec.encodeRegion(CompanionRegionPayload(kind, revision = revision, selectionId = id))))
    /** Every setting read, then a status read out on the shared lane. */
    private fun heldSettings(): ConfigurationFixture {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        assertTrue(f.runtime.readRadioRegion()); f.regionReply(0x81, 1u)
        assertTrue(f.runtime.readPublicProfile()); f.profileReply(0x81, 3u, "Jake")
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        assertEquals(1, f.last().kind, "a status read holds the lane")
        assertFalse(f.settings().busy)
        return f
    }

    @Test fun aNameSavedDuringAStatusReadWaitsAndGoesByItself() {
        val f = heldSettings()
        val count = f.gatt.commands.size
        assertTrue(f.runtime.savePersonName("Board B", null))
        assertEquals(V1SettingsItem.NAME, f.settings().saving, "the screen says so at once")
        assertEquals(count, f.gatt.commands.size)
        assertFalse(f.runtime.savePersonName("Other", null), "one save at a time")
        f.statusReply(f.readySession().snapshot)
        assertEquals(8, f.last().kind)
        assertEquals("Board B", checkNotNull(io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.decode(f.last().payload)).name)
        f.profileReply(0x82, 4u, "Board B")
        assertEquals(4, f.last().kind)
        assertEquals(V1SettingsItem.NAME, f.settings().saving, "half is not saved")
        f.nameReply(io.github.nbjelanovic.otprotocol.CompanionNameKind.APPLIED, 2u, "Board B")
        assertEquals(V1NameSave.SAVED, f.settings().nameSave)
        assertNull(f.settings().saving); assertNull(f.settings().saveFailed)
        f.runtime.close()
        assertFalse(f.scheduler.hasOpenTimers())
    }

    @Test fun theOtherSettingsWaitTheSameWay() {
        listOf(V1SettingsItem.NEARBY to 8, V1SettingsItem.REGION to 6, V1SettingsItem.CLOCK to 5).forEach { (item, kind) ->
            val f = heldSettings()
            assertTrue(when (item) {
                V1SettingsItem.NEARBY -> f.runtime.writePublicProfile("Jake", false)
                V1SettingsItem.REGION -> f.runtime.writeRadioRegion(2)
                else -> f.runtime.synchronizeDisplayTime()
            }, "$item")
            assertEquals(item, f.settings().saving)
            f.statusReply(f.readySession().snapshot)
            assertEquals(kind, f.last().kind, "$item")
            when (item) {
                V1SettingsItem.NEARBY -> f.profileReply(0x82, 4u, "Jake", false)
                V1SettingsItem.REGION -> f.regionReply(0x82, 2u, 2)
                else -> f.clock()
            }
            assertNull(f.settings().saving, "$item"); assertNull(f.settings().saveFailed, "$item")
            f.runtime.close()
        }
    }

    @Test fun aSaveThatWaitedBehindAReadReadsWhatThatReadCleared() {
        val f = heldSettings()
        f.statusReply(f.readySession().snapshot)
        assertTrue(f.runtime.readDeviceName())  // Clears the public profile's revision too.
        assertTrue(f.runtime.savePersonName("Board B", null))
        f.nameReply(io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT, 1u, "Jake")
        assertEquals(1, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.decode(f.last().payload)).kind)
        f.profileReply(0x81, 3u, "Jake", false)
        val write = checkNotNull(io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.decode(f.last().payload))
        assertEquals(2, write.kind); assertEquals("Board B", write.name)
        assertFalse(write.visible, "Discoverable stays as the device has it")
        f.runtime.close()
    }

    @Test fun aSaveWithoutAnAnswerSaysSoUntilTheDeviceShowsIt() {
        val f = heldSettings()
        assertTrue(f.runtime.writeRadioRegion(2))
        f.statusReply(f.readySession().snapshot)
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS)
        assertNull(f.settings().saving)
        assertEquals(V1SettingsItem.REGION, f.settings().saveFailed)
        assertTrue(f.runtime.readRadioRegion()); f.regionReply(0x81, 1u, 1)
        assertEquals(V1SettingsItem.REGION, f.settings().saveFailed, "the device still has the old region")
        assertTrue(f.runtime.readRadioRegion()); f.regionReply(0x81, 2u, 2)
        assertNull(f.settings().saveFailed, "only the answer was lost")
        f.runtime.close()
    }

    @Test fun aSaveTheLinkCutShortIsSaidOnTheNextConnection() {
        val f = heldSettings()
        assertTrue(f.runtime.savePersonName("Board B", null))
        val connections = f.facade.connections.size
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        repeat(20) { if (f.facade.connections.size == connections) f.scheduler.runNext() }
        f.negotiate(18u); f.name("Jake"); f.clock()
        assertNull(f.settings().saving, "it is not sent by itself later")
        assertEquals(V1SettingsItem.NAME, f.settings().saveFailed)
        f.runtime.close()
    }

    @Test fun aSaveThatNeverGetsItsTurnFailsInTime() {
        val f=ConfigurationFixture(profile=127,optIn=true);f.name();f.clock()
        val source=assertNotNull(f.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        source.pollOffer();f.respond(0x89,ConfirmationTestPayloads.offer())
        assertTrue(source.submit(assertNotNull(source.pollOffer()),V1GroupConfirmationDecision.CONFIRM))
        source.close()  // The lane stays held for this connection.
        val count=f.gatt.commands.size
        assertTrue(f.runtime.synchronizeDisplayTime())
        f.scheduler.advanceBy(SETTINGS_WRITE_WAIT_MILLIS-1);assertEquals(V1SettingsItem.CLOCK,f.settings().saving)
        f.scheduler.advanceBy(1)
        assertNull(f.settings().saving);assertEquals(V1SettingsItem.CLOCK,f.settings().saveFailed)
        assertEquals(count,f.gatt.commands.size)
        f.runtime.disconnect();assertFalse(f.scheduler.hasOpenTimers())
    }

    @Test fun protectedDeviceParametersReachSessionAndRedactedLogAfterBothPages() {
        val directory = java.nio.file.Files.createTempDirectory("meshtrail-f11-test").toFile()
        try {
            val log = MeshTrailOperationLog(directory)
            val f = ConfigurationFixture(profile = 5, parameterSupport = true, onParameters = { parameters ->
                assertTrue(log.appendBatch(1, meshTrailParameterEntries(parameters)))
            })
            f.name(); f.clock()
            f.runtime.setStatusRefreshForeground(true)
            f.scheduler.advanceBy(0)
            f.statusReply(f.readySession().snapshot)
            val initial = f.last()
            assertEquals(0x09, initial.kind)
            assertContentEquals(byteArrayOf(0x4f, 0x54, 0x44, 0x51, 1, 0, 0, 0), initial.payload)
            assertNull(f.readySession().deviceParameters)

            val record = parameterRecord()
            f.respond(0x8b, parameterPage(record, 0), initial.exchangeId - 1u)
            assertEquals(initial.exchangeId, f.last().exchangeId)
            f.respond(0x8b, parameterPage(record, 0))
            val continuation = f.last()
            assertEquals(0x09, continuation.kind)
            assertEquals(initial.exchangeId + 1u, continuation.exchangeId)
            assertEquals(initial.exchangeId.toInt(), java.nio.ByteBuffer.wrap(continuation.payload)
                .order(java.nio.ByteOrder.LITTLE_ENDIAN).getInt(8))
            assertNull(f.readySession().deviceParameters)
            assertFalse(f.runtime.readRadioRegion())
            f.respond(0x8b, parameterPage(record, 1))
            assertEquals(42, f.readySession().deviceParameters?.snapshot?.battery?.value?.percent)
            assertTrue(log.exportText().contains("Board battery: age_ms=0 millivolts=3700 percent=42"))
            f.respond(0x8b, parameterPage(record, 1))
            assertEquals(1, log.exportText().lineSequence().count { "Board battery:" in it })
            assertTrue(f.runtime.readRadioRegion())
            f.runtime.close()
        } finally {
            directory.deleteRecursively()
        }
    }

    @Test fun benchF7AuthorityAndOutboxKeepTheirLaneAcrossF11ParameterPages() {
        val readings = mutableListOf<io.github.nbjelanovic.otprotocol.CompanionDeviceParameters>()
        val f = ConfigurationFixture(
            profile = 6, withSessionOwner = true, outboxStorage = MemoryTextOutboxStorage(),
            benchTextRecord = f7BenchPinRecord(), parameterSupport = true, onParameters = { readings += it },
        )
        val owner = checkNotNull(f.owner)
        val record = parameterRecord()
        val authority = assertNotNull(CompanionAuthorityCodec.decodeRequest(f.gatt.commands.last()))
        val negotiationWrites = f.gatt.commands.size
        f.respond(0x8b, parameterPage(record, 0), authority.exchange)
        assertIs<BleRuntimeState.Negotiating>(f.runtime.state)
        assertEquals(negotiationWrites, f.gatt.commands.size)
        assertTrue(readings.isEmpty())

        f.completeBenchAuthority()
        f.name()
        f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val firstPage = f.last()
        assertEquals(0x09, firstPage.kind)
        assertNull(CompanionAuthorityCodec.decodeRequest(f.gatt.commands.last()))

        val text = "Meet at the trailhead"
        assertTrue(owner.submitText(assertNotNull(owner.state.textMessages.recipient), text))
        f.scheduler.advanceBy(0)
        assertEquals(V1QueuedText(text, "Waiting"), owner.state.textMessages.queued.single())
        assertTrue(textOutboxCommands(f).isEmpty())

        f.respond(0x8b, parameterPage(record, 0), authority.exchange)
        assertEquals(firstPage.exchangeId, f.last().exchangeId)
        f.respond(0x8b, parameterPage(record, 0))
        assertTrue(readings.isEmpty())
        assertEquals(firstPage.exchangeId + 1u, f.last().exchangeId)
        f.respond(0x8b, parameterPage(record, 1))
        assertEquals(42, readings.single().battery?.value?.percent)
        assertEquals(42, f.readySession().deviceParameters?.snapshot?.battery?.value?.percent)

        f.scheduler.advanceBy(1_000)
        val sent = textOutboxCommands(f).single()
        assertEquals(text, sent.text)
        assertEquals(authority.exchange, sent.reference.authorityExchange)
        textResult(f)
        textDelivery(f, 1u, 2)
        textDelivery(f, 2u, 3)
        assertEquals(V1QueuedText(text, "Delivered to the device"), owner.state.textMessages.queued.single())
        owner.close()
    }

    // I-523 (bench 2026-12-23): the first page took 4 s, the second got the 1 s left, and the next request went to a
    // board still working on it. The board refused it and the app hung up.
    @Test fun aSlowFirstPageOfReadingsLeavesOutTheSecondAndFreesTheSlot() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.statusReply(f.readySession().snapshot)
        f.now += 4_000L
        f.scheduler.advanceBy(4_000L)
        val sent = f.gatt.commands.size
        f.respond(0x8b, parameterPage(parameterRecord(), 0))
        assertEquals(sent, f.gatt.commands.size, "no second page")
        assertNull(f.readySession().deviceParameters)
        assertTrue(f.runtime.readRadioRegion())
        f.runtime.close()
    }

    @Test fun theNextRequestWaitsWhileTheBoardMayStillWorkOnThePageOfReadings() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.statusReply(f.readySession().snapshot)
        val record = parameterRecord()
        f.now += 2_500L
        f.scheduler.advanceBy(2_500L)
        f.respond(0x8b, parameterPage(record, 0))
        val second = f.last()
        assertEquals(0x09, second.kind)
        val sent = f.gatt.commands.size
        // Past the 5 s both pages share: the board can still be on the second one.
        f.now += BOARD_REQUEST_TIMEOUT_MILLIS - 1
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS - 1)
        assertFalse(f.runtime.readRadioRegion())
        assertEquals(sent, f.gatt.commands.size)
        // Its late answer is too old to show, but the slot is free at once.
        f.respond(0x8b, parameterPage(record, 1), second.exchangeId)
        assertNull(f.readySession().deviceParameters)
        assertTrue(f.runtime.readRadioRegion())
        f.runtime.close()
    }

    @Test fun aPageOfReadingsThatIsNeverAnsweredFreesTheSlot() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.statusReply(f.readySession().snapshot)
        assertEquals(0x09, f.last().kind)
        f.now += BOARD_REQUEST_TIMEOUT_MILLIS
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS - 1)
        assertFalse(f.runtime.readRadioRegion())
        f.scheduler.advanceBy(1)
        assertTrue(f.runtime.readRadioRegion())
        f.runtime.close()
    }

    @Test fun aBusyBoardKeepsTheLinkAndTheAnswerGetsItsFullTimeAgain() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        assertTrue(f.runtime.readRadioRegion())
        val asked = f.last().exchangeId
        f.scheduler.advanceBy(3_900)
        f.gatt.emit(BleGattEvent.CommandDelayed)
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS - 1)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        assertEquals(asked, f.last().exchangeId, "nothing else goes while it waits")
        assertFalse(f.runtime.readRadioRegion())
        f.scheduler.advanceBy(1)
        assertTrue(f.runtime.readRadioRegion())
        // The board stayed busy for as long as the app tries: this command ends, the link and the next one go on.
        val refused = f.last().exchangeId
        f.gatt.emit(BleGattEvent.CommandNotTaken)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        assertFalse(f.gatt.closed)
        assertTrue(f.runtime.readRadioRegion())
        assertNotEquals(refused, f.last().exchangeId)
        f.runtime.close()
    }

    @Test fun aBusyBoardIsAskedForItsVersionAgainAndIsNotTakenForAnOlderOne() {
        val check = io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        assertEquals(check, f.last().kind)
        val first = f.last().exchangeId
        f.gatt.emit(BleGattEvent.CommandNotTaken)
        assertEquals(check, f.last().kind)
        assertNotEquals(first, f.last().exchangeId)
        assertEquals(V1CompatibilityVerdict.CHECKING, f.readySession().configuration?.compatibility?.verdict)
        f.compatible()
        assertEquals(V1CompatibilityVerdict.COMPATIBLE, f.readySession().configuration?.compatibility?.verdict)
        f.name(); f.clock()
        f.runtime.close()
    }

    // I-242: the Diagnostics screen asks for board readings every few seconds only while it is open.
    @Test fun diagnosticsReadsBoardEveryFewSecondsOnlyWhileOpen() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(parameterRecord(1), 0))
        f.respond(0x8b, parameterPage(parameterRecord(1), 1))
        assertEquals(1L, f.readySession().deviceParameters?.snapshot?.sequence)
        val idle = f.gatt.commands.size
        f.scheduler.advanceBy(DIAGNOSTICS_REFRESH_INTERVAL_MILLIS)
        assertEquals(idle, f.gatt.commands.size)

        f.runtime.setDiagnosticsActive(true)
        f.scheduler.advanceBy(0)
        assertEquals(idle + 1, f.gatt.commands.size)
        assertEquals(1, f.last().kind)
        f.now += DIAGNOSTICS_REFRESH_INTERVAL_MILLIS
        f.statusReply(f.readySession().snapshot)
        assertEquals(0x09, f.last().kind)
        f.respond(0x8b, parameterPage(parameterRecord(2), 0))
        f.respond(0x8b, parameterPage(parameterRecord(2), 1))
        assertEquals(2L, f.readySession().deviceParameters?.snapshot?.sequence)
        assertEquals(f.now, f.readySession().deviceParameters?.receivedAtMillis)
        val fast = f.gatt.commands.size
        f.scheduler.advanceBy(DIAGNOSTICS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(fast, f.gatt.commands.size)
        f.scheduler.advanceBy(1)
        assertEquals(fast + 1, f.gatt.commands.size)
        f.now += DIAGNOSTICS_REFRESH_INTERVAL_MILLIS
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(parameterRecord(3), 0))
        f.respond(0x8b, parameterPage(parameterRecord(3), 1))
        assertEquals(3L, f.readySession().deviceParameters?.snapshot?.sequence)

        // Closing the screen: the refresh already planned runs once, then the normal 30 s pace.
        f.runtime.setDiagnosticsActive(false)
        f.scheduler.advanceBy(DIAGNOSTICS_REFRESH_INTERVAL_MILLIS)
        val closed = f.gatt.commands.size
        f.now += DIAGNOSTICS_REFRESH_INTERVAL_MILLIS
        f.statusReply(f.readySession().snapshot)
        assertEquals(closed, f.gatt.commands.size)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(closed, f.gatt.commands.size)
        f.scheduler.advanceBy(1)
        assertEquals(closed + 1, f.gatt.commands.size)
        f.runtime.close()
    }

    // D-339 item 1.5: the strip's LoRa arrows. Readings every few seconds only while an app screen is in front and the
    // device reports radio counters; a device without them keeps the 30 s pace (no extra reads).
    @Test fun theStripReadsTheRadioEveryFewSecondsOnlyWhenTheDeviceReportsIt() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(parameterRecord(1), 0))
        f.respond(0x8b, parameterPage(parameterRecord(1), 1))
        val idle = f.gatt.commands.size
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(idle, f.gatt.commands.size, "no radio counters: the normal pace")
        f.now += STATUS_REFRESH_INTERVAL_MILLIS
        f.scheduler.advanceBy(1)
        assertEquals(idle + 1, f.gatt.commands.size)
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(radioRecord(2, tx = 5, rx = 7), 0))
        f.respond(0x8b, parameterPage(radioRecord(2, tx = 5, rx = 7), 1))
        assertEquals(2L, f.readySession().deviceParameters?.snapshot?.sequence)
        assertEquals(5L, f.readySession().deviceParameters?.snapshot?.radioCounters?.value?.txCompleted)
        assertNull(f.readySession().deviceParameters?.previousRadio, "the link's first radio reading")
        val fast = f.gatt.commands.size
        f.scheduler.advanceBy(DIAGNOSTICS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(fast, f.gatt.commands.size)
        f.now += DIAGNOSTICS_REFRESH_INTERVAL_MILLIS
        f.scheduler.advanceBy(1)
        assertEquals(fast + 1, f.gatt.commands.size)
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(radioRecord(3, tx = 6, rx = 7), 0))
        f.respond(0x8b, parameterPage(radioRecord(3, tx = 6, rx = 7), 1))
        assertEquals(5L, f.readySession().deviceParameters?.previousRadio?.txCompleted)
        assertEquals(6L, f.readySession().deviceParameters?.snapshot?.radioCounters?.value?.txCompleted)
        // No screen in front: no reads at all.
        f.runtime.setStatusRefreshForeground(false)
        val background = f.gatt.commands.size
        f.scheduler.advanceBy(3 * DIAGNOSTICS_REFRESH_INTERVAL_MILLIS)
        assertEquals(background, f.gatt.commands.size)
        f.runtime.close()
    }

    private fun radioRecord(sequence: Int, tx: Int, rx: Int): ByteArray =
        parameterRecord(sequence).also {
            java.nio.ByteBuffer.wrap(it).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
                putInt(24, 1 or 0b1000)
                putInt(64, tx); putInt(68, tx); putInt(72, rx)
            }
        }

    @Test fun diagnosticsWaitsForAScreenAndForTheTextLane() {
        val f = ConfigurationFixture(profile = 5, parameterSupport = true)
        f.name(); f.clock()
        val count = f.gatt.commands.size
        // Open, but no app screen observes: no polling and no link signal reads.
        f.runtime.setDiagnosticsActive(true)
        f.scheduler.advanceBy(3 * DIAGNOSTICS_REFRESH_INTERVAL_MILLIS)
        assertEquals(count, f.gatt.commands.size)
        assertEquals(0, f.gatt.remoteSignalReads)
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        assertEquals(count + 1, f.gatt.commands.size)
        // The status request holds the lane; a configuration read waits rather than racing it.
        assertFalse(f.runtime.readRadioRegion())
        f.statusReply(f.readySession().snapshot)
        f.respond(0x8b, parameterPage(parameterRecord(1), 0))
        f.respond(0x8b, parameterPage(parameterRecord(1), 1))
        assertTrue(f.runtime.readRadioRegion())
        // While the region read is outstanding the diagnostics refresh waits, then goes.
        val withRegion = f.gatt.commands.size
        f.scheduler.advanceBy(DIAGNOSTICS_REFRESH_INTERVAL_MILLIS)
        assertEquals(withRegion, f.gatt.commands.size)
        f.runtime.setStatusRefreshForeground(false)
        val reads = f.gatt.remoteSignalReads
        f.scheduler.advanceBy(3 * DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(reads, f.gatt.remoteSignalReads)
        f.runtime.close()
    }

    // D-358: the strip shows the link's Bluetooth signal while an app screen is in front (every few seconds);
    // Diagnostics reads it faster. Nothing is read in the background or after the link closed.
    @Test fun theLinkSignalIsReadWhileAScreenIsInFrontAndFasterInDiagnostics() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        f.scheduler.advanceBy(3 * PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(0, f.gatt.remoteSignalReads, "no screen in front: no reads")

        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(PHONE_SIGNAL_INTERVAL_MILLIS - 1)
        assertEquals(0, f.gatt.remoteSignalReads)
        f.scheduler.advanceBy(1)
        assertEquals(1, f.gatt.remoteSignalReads)
        f.now += 50
        f.gatt.emit(BleGattEvent.RemoteSignalRead(-71))
        assertEquals(BlePhoneSignalReading(-71, f.now), f.readySession().phoneSignal)
        f.gatt.emit(BleGattEvent.RemoteSignalRead(-200))
        assertEquals(-71, f.readySession().phoneSignal?.rssiDbm, "not a reading")

        f.runtime.setDiagnosticsActive(true)
        val before = f.gatt.remoteSignalReads
        f.scheduler.advanceBy(DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(before + 1, f.gatt.remoteSignalReads, "Diagnostics reads faster")
        // A refused read is tried again at the next tick and never fails the link.
        f.gatt.remoteSignalResult = false
        f.scheduler.advanceBy(DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(before + 2, f.gatt.remoteSignalReads)
        f.gatt.remoteSignalResult = true
        assertIs<BleRuntimeState.Ready>(f.runtime.state)

        // Closing Diagnostics keeps the strip's signal and its slower pace.
        f.runtime.setDiagnosticsActive(false)
        assertEquals(-71, f.readySession().phoneSignal?.rssiDbm)
        val slow = f.gatt.remoteSignalReads
        f.scheduler.advanceBy(PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(slow + 1, f.gatt.remoteSignalReads)

        f.runtime.setStatusRefreshForeground(false)
        val background = f.gatt.remoteSignalReads
        f.scheduler.advanceBy(3 * PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(background, f.gatt.remoteSignalReads, "no reads once no screen is in front")
        f.runtime.close()
        f.scheduler.advanceBy(3 * PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(background, f.gatt.remoteSignalReads)
    }

    @Test fun sessionOwnerKeepsDiagnosticsOnOnlyWhileAScreenObserves() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name(); f.clock()
        val owner = checkNotNull(f.owner)
        owner.setDiagnosticsActive(true)
        f.scheduler.advanceBy(3 * DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(0, f.gatt.remoteSignalReads)

        val observation = checkNotNull(owner.observe {})
        owner.setDiagnosticsActive(true)
        f.scheduler.advanceBy(DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS)
        assertEquals(1, f.gatt.remoteSignalReads)
        // The last screen leaving turns Diagnostics off; coming back does not turn it on by itself. D-358: the
        // strip's own read goes on at its slower pace once a screen is back.
        observation.close()
        val resumed = checkNotNull(owner.observe {})
        f.scheduler.advanceBy(PHONE_SIGNAL_INTERVAL_MILLIS - 1)
        assertEquals(1, f.gatt.remoteSignalReads)
        f.scheduler.advanceBy(1)
        assertEquals(2, f.gatt.remoteSignalReads)
        resumed.close()
        owner.close()
    }

    private fun parameterRecord(sequence: Int = 1): ByteArray =
        java.nio.ByteBuffer.allocate(212).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
            putShort(6, 212)
            putInt(8, sequence)
            putInt(24, 1)
            putShort(36, 3700)
            put(38, 42)
        }.array()

    private fun parameterPage(record: ByteArray, page: Int): ByteArray =
        byteArrayOf(0x4f, 0x54, 0x44, 0x52, 1, page.toByte(), 0, 0) +
            if (page == 0) record.copyOfRange(0, 120) else record.copyOfRange(120, 212)

    @Test fun statusRefreshWaitsForConfigurationAndNeverPollsAfterDisconnect() {
        val f = ConfigurationFixture(profile = 5)
        val count = f.gatt.commands.size
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        assertEquals(count, f.gatt.commands.size)
        f.name(); f.clock()
        // I-453: the read that waited goes as soon as the lane frees, not on its next timer.
        val configuredCount = f.gatt.commands.size - 1
        assertEquals(1, f.last().kind)
        f.scheduler.advanceBy(1_000)
        assertEquals(configuredCount + 1, f.gatt.commands.size)
        val oldStatus = checkNotNull(CompanionSemanticCodec.encodeStatusSnapshot(f.readySession().snapshot).value)
        val lateReply = checkNotNull(f.codec.encodeFrame(CompanionConfigurationFrame(
            kind = 0x81,
            sessionNonce = f.nonce,
            exchangeId = f.last().exchangeId,
            payload = oldStatus,
            minorVersion = 5,
        )))
        f.runtime.disconnect()
        f.scheduler.advanceBy(3 * STATUS_REFRESH_INTERVAL_MILLIS)
        f.gatt.emitStale(BleGattEvent.StreamIndication(lateReply))
        assertEquals(BleRuntimeState.Idle, f.runtime.state)
        assertEquals(configuredCount + 1, f.gatt.commands.size)
    }

    @Test fun statusRefreshRejectsUncorrelatedRegressingContradictoryAndLateReplies() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val before = f.readySession()
        val fresh = before.snapshot.copy(revision = before.snapshot.revision + 1)
        f.now += 250
        f.statusReply(fresh, f.last().exchangeId - 1u)
        f.statusReply(before.snapshot.copy(revision = before.snapshot.revision - 1))
        f.statusReply(before.snapshot.copy(gnss = CompanionGnssState.UNKNOWN))
        assertEquals(before.snapshot, f.readySession().snapshot)
        assertEquals(before.statusReadAtMillis, f.readySession().statusReadAtMillis)

        f.now += ACTION_RESULT_TIMEOUT_MILLIS
        f.statusReply(fresh)
        assertEquals(before.statusReadAtMillis, f.readySession().statusReadAtMillis)
        val count = f.gatt.commands.size
        f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS)
        f.statusReply(fresh)
        assertEquals(before.snapshot, f.readySession().snapshot)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(count + 1, f.gatt.commands.size)
        f.statusReply(before.snapshot)
        assertEquals(f.now, f.readySession().statusReadAtMillis)
    }

    @Test fun expiredStatusReplyDoesNotInterruptLaterResetRequest() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val statusId = f.last().exchangeId
        val oldStatus = f.readySession().snapshot
        f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS)
        assertTrue(f.runtime.submitFactoryReset())
        assertIs<BleRuntimeState.FactoryResetRequesting>(f.runtime.state)
        f.statusReply(oldStatus, statusId)
        assertIs<BleRuntimeState.FactoryResetRequesting>(f.runtime.state)
        val receipt = checkNotNull(CompanionSemanticCodec.decodeActionRequest(f.last().payload).value)
            .factoryResetReceipt
        val result = CompanionActionResult(
            CompanionActionKind.FACTORY_RESET,
            factoryResetReceipt = receipt,
            disposition = CompanionActionDisposition.ADMITTED,
        )
        f.respond(0x82, checkNotNull(CompanionSemanticCodec.encodeActionResult(result).value))
        assertIs<BleRuntimeState.FactoryResetErasing>(f.runtime.state)
    }

    private fun ConfigurationFixture.readySession() = assertIs<BleRuntimeState.Ready>(runtime.state).session

    // D-352, D-353, D-354: the version check is the first command on a profile 5 link; the others wait for its answer.
    @Test fun theVersionCheckGoesFirstAndItsAnswerLetsTheOthersGo() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        val request = f.last()
        assertEquals(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND, request.kind)
        assertEquals(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.APP,
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.decodeRequest(request.payload))
        assertEquals(V1CompatibilityVerdict.CHECKING, f.readySession().configuration?.compatibility?.verdict)
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1, 0x700uL))
        val found = checkNotNull(f.readySession().configuration?.compatibility)
        assertEquals(V1CompatibilityVerdict.COMPATIBLE, found.verdict)
        assertEquals(1, found.deviceStep)
        // A build without the radio: region, factory reset and GNSS only.
        assertTrue(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.REGION_CONFIGURATION))
        assertFalse(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_MESSAGES))
        f.name(); f.clock()
    }

    // TRANSITION (D-353): a device from before the version check never answers; after the usual wait it is served as
    // before, with every feature, and the link stays up.
    @Test fun aDeviceThatNeverAnswersTheVersionCheckIsServedAsBefore() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        assertEquals(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND, f.last().kind)
        f.scheduler.advanceBy(6_000)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        val found = checkNotNull(f.readySession().configuration?.compatibility)
        assertEquals(V1CompatibilityVerdict.OLDER_DEVICE, found.verdict)
        assertNull(found.deviceStep)
        assertTrue(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_MESSAGES))
        f.name(); f.clock()
    }

    @Test fun anAppTooOldForTheDeviceSendsOnlyTheNameAndTimeReads() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false, groupChat = {})
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.APP_UPDATE_NEEDED, 3, 2,
            io.github.nbjelanovic.otprotocol.CompanionFeature.ALL))
        assertEquals(V1CompatibilityVerdict.APP_UPDATE_NEEDED, f.readySession().configuration?.compatibility?.verdict)
        f.name(); f.clock()
        val sent = f.gatt.commands.size
        f.scheduler.advanceBy(60_000)
        assertEquals(sent, f.gatt.commands.size, "no group read, poll or other command after the name and time")
        assertFalse(f.runtime.submitBoardGroupAction(V1BoardGroupAction.Refresh))
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
    }

    // #581 bench (2026-12-21, both boards on firmware 6e44e85f): today's firmware refuses the unknown kind 0x0d
    // ("selected command refused kind=0x0d reason=3") with an ATT error on the write. The phone must still connect:
    // the device is served as before, at once, with no 6 s wait.
    @Test fun aRefusedVersionCheckMeansAnOlderDeviceAtOnceAndTheLinkStaysUp() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        assertEquals(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND, f.last().kind)
        f.gatt.emit(BleGattEvent.VersionCheckRefused)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        val found = checkNotNull(f.readySession().configuration?.compatibility)
        assertEquals(V1CompatibilityVerdict.OLDER_DEVICE, found.verdict)
        assertTrue(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_MESSAGES))
        // The name read goes now, not after the 6 s wait.
        f.name(); f.clock()
        // A late refusal (nothing waiting) changes nothing.
        f.gatt.emit(BleGattEvent.VersionCheckRefused)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
    }

    // #581 review: the version check holds only the configuration lane. Status actions and factory reset go while it
    // waits (up to 6 s on a device that never answers).
    // I-443 (2026-12-21 bench): the device takes one command at a time. A status read written while the version check
    // was out was refused ("selected command refused kind=0x01 reason=1") and the refusal ended the link. The check
    // holds the lane like any command; it is answered (or refused) at once, so nothing waits long behind it.
    @Test fun nothingElseIsWrittenWhileTheVersionCheckIsOut() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        val check = io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND
        assertEquals(check, f.last().kind)
        val written = f.gatt.commands.size
        assertFalse(f.runtime.submitAction(quickStatus()), "a status action waits for the check's answer")
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(3_000)
        assertEquals(written, f.gatt.commands.size, "no status read overlaps the check")
        f.compatible()
        f.name(); f.clock()
        // I-453: the status read that waited for the check goes first; the action goes once it is answered.
        assertEquals(1, f.last().kind)
        f.statusReply(f.readySession().snapshot)
        assertTrue(f.runtime.submitAction(quickStatus()))
    }

    // #581 review: a group action tapped while the check was out never waits for the whole session.
    @Test fun aGroupActionWaitingForTheCheckIsDroppedWithAReasonWhenAnUpdateIsNeeded() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        assertTrue(f.runtime.submitBoardGroupAction(V1BoardGroupAction.Refresh), "kept to go after the check")
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.APP_UPDATE_NEEDED, 2, 2, 0uL))
        assertEquals(GROUP_ACTION_UPDATE_NEEDED, f.runtime.boardGroupState().notice)
        f.name(); f.clock()
        val sent = f.gatt.commands.size
        f.scheduler.advanceBy(30_000)
        assertEquals(sent, f.gatt.commands.size, "the dropped action never goes")
    }

    // #581 review: an answer this app can't read (a later version byte, an unknown status) is a newer device: update
    // the app, and the link stays up.
    @Test fun aVersionCheckAnswerThisAppCantReadMeansUpdateTheApp() {
        for (mutate in listOf<(ByteArray) -> Unit>({ it[4] = 2 }, { it[8] = 9 })) {
            val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
            val payload = checkNotNull(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.encodeReply(
                io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
                    io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1, 1uL))).also(mutate)
            val request = f.last()
            val frame = ByteArray(20 + payload.size).also {
                "OTC0".encodeToByteArray().copyInto(it); it[5] = 5; it[6] = 0x91.toByte(); it[17] = 1
                java.nio.ByteBuffer.wrap(it).order(java.nio.ByteOrder.LITTLE_ENDIAN).putInt(8, f.nonce.toInt())
                    .putInt(12, request.exchangeId.toInt()).putShort(18, payload.size.toShort())
                payload.copyInto(it, 20)
            }
            f.gatt.emit(BleGattEvent.StreamIndication(frame))
            assertIs<BleRuntimeState.Ready>(f.runtime.state)
            assertEquals(V1CompatibilityVerdict.APP_UPDATE_NEEDED, f.readySession().configuration?.compatibility?.verdict)
            f.name()
        }
    }

    @Test fun aDeviceTooOldForTheAppIsToldByTheStepsEvenWhenItSaysOk() {
        val f = ConfigurationFixture(profile = 5, answerCompatibility = false)
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 0, 0,
            io.github.nbjelanovic.otprotocol.CompanionFeature.ALL))
        assertEquals(V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED, f.readySession().configuration?.compatibility?.verdict)
        assertFalse(f.runtime.submitBoardGroupAction(V1BoardGroupAction.Refresh))
    }

    // The device answers any other command with the version check's reply when it no longer serves this app.
    @Test fun theVersionCheckReplyToAnotherCommandMeansUpdateTheApp() {
        val f = ConfigurationFixture(profile = 5)
        val name = f.last()
        assertEquals(4, name.kind)
        f.respond(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.RESPONSE_KIND,
            checkNotNull(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.encodeReply(
                io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
                    io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.APP_UPDATE_NEEDED, 2, 2, 0uL))), name.exchangeId)
        assertEquals(V1CompatibilityVerdict.APP_UPDATE_NEEDED, f.readySession().configuration?.compatibility?.verdict)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
    }

    @Test fun profileThreeHasNoVersionCheck() {
        val f = ConfigurationFixture(profile = 3, answerCompatibility = false)
        assertEquals(4, f.last().kind)
        assertNull(f.readySession().configuration?.compatibility)
    }

    private fun ConfigurationFixture.statusReply(snapshot: CompanionStatusSnapshot, exchange: UInt = last().exchangeId) {
        respond(0x81, checkNotNull(CompanionSemanticCodec.encodeStatusSnapshot(snapshot).value), exchange)
    }

    private fun pairingRequest() = CompanionActionRequest(
        CompanionActionKind.START_ENROLLMENT,
        enrollmentRole = io.github.nbjelanovic.otprotocol.CompanionEnrollmentRole.INITIATOR,
        pairingCode = 123456,
    )

    private fun ConfigurationFixture.pairingState(): BoardPairingState? =
        (runtime.state as? BleRuntimeState.Ready)?.session?.boardPairing

    private fun ConfigurationFixture.pairingResult(
        disposition: CompanionActionDisposition,
        stale: Boolean = false,
    ) {
        val payload = checkNotNull(CompanionSemanticCodec.encodeActionResult(
            CompanionActionResult(CompanionActionKind.START_ENROLLMENT, disposition = disposition),
        ).value)
        respond(0x82, payload, stale = stale)
    }

    private fun ConfigurationFixture.pairingStatus(
        result: CompanionPairingResult, exchange: UInt = last().exchangeId,
    ) {
        respond(0x81, checkNotNull(CompanionSemanticCodec.encodePairingStatusSnapshot(
            CompanionPairingStatusSnapshot(readySession().snapshot, result),
        ).value), exchange)
    }

    @Test fun pairingStatusPreservesOriginAfterAdmissionAndReportsBothWithoutTelemetryChange() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val origin = f.last().exchangeId.toLong()
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        assertContentEquals(CompanionSemanticCodec.encodePairingSnapshotRequest(), f.last().payload)
        val before = f.readySession().snapshot
        f.pairingStatus(CompanionPairingResult(
            CompanionPairingState.RUNNING, originExchangeId = origin,
            originSessionNonce = f.nonce.toLong(), revision = 1,
        ))
        assertIs<BoardPairingState.Ready>(f.pairingState())
        f.scheduler.advanceBy(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
        f.pairingStatus(CompanionPairingResult(
            CompanionPairingState.PAIRED_LOCAL, peerShortId = 10, originExchangeId = origin,
            originSessionNonce = f.nonce.toLong(), revision = 2,
        ))
        val local = assertIs<BoardPairingState.Result>(f.pairingState())
        assertFalse(local.historical)
        assertEquals("Paired with device 000A", boardPairingResultText(local.result).first)
        assertEquals(before, f.readySession().snapshot)
        val localWrites = f.gatt.commands.size
        f.scheduler.advanceBy(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS - 1)
        assertEquals(localWrites, f.gatt.commands.size)
        f.scheduler.advanceBy(1)
        assertEquals(localWrites + 1, f.gatt.commands.size)
        assertContentEquals(CompanionSemanticCodec.encodePairingSnapshotRequest(), f.last().payload)
        f.pairingStatus(local.result.copy(state = CompanionPairingState.PAIRED_BOTH, revision = 3))
        assertEquals("Both devices paired", boardPairingResultText(
            assertIs<BoardPairingState.Result>(f.pairingState()).result).first)
        val bothWrites = f.gatt.commands.size
        f.scheduler.advanceBy(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(bothWrites, f.gatt.commands.size)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS - PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(bothWrites + 1, f.gatt.commands.size)
    }

    // I-453 (2026-12-22 15:45 bench): the chat and location reads took the lane again each time it freed, and the
    // pairing's status read never found it free, so neither phone showed the result after both approved.
    @Test fun aStatusReadThatFoundTheLaneHeldGoesFirstOnceTheLaneFrees() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val origin = f.last().exchangeId.toLong()
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.pairingStatus(CompanionPairingResult(
            CompanionPairingState.RUNNING, originExchangeId = origin,
            originSessionNonce = f.nonce.toLong(), revision = 1,
        ))
        assertTrue(f.runtime.readDeviceName())
        assertEquals(4, f.last().kind)
        f.scheduler.advanceBy(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(4, f.last().kind)  // the lane is held: the read waits
        val held = f.gatt.commands.size
        f.name()
        assertEquals(held + 1, f.gatt.commands.size)  // at once, not on the next timer
        assertContentEquals(CompanionSemanticCodec.encodePairingSnapshotRequest(), f.last().payload)
        f.pairingStatus(CompanionPairingResult(
            CompanionPairingState.PAIRED_BOTH, peerShortId = 10, originExchangeId = origin,
            originSessionNonce = f.nonce.toLong(), revision = 2,
        ))
        assertEquals("Both devices paired", boardPairingResultText(
            assertIs<BoardPairingState.Result>(f.pairingState()).result).first)
        // The 1 s retry the held read had set was cancelled: no second read follows.
        val done = f.gatt.commands.size
        f.scheduler.advanceBy(1_000)
        assertEquals(done, f.gatt.commands.size)
    }

    @Test fun oldLocalPairingResultCannotReplaceNewRefusal() {
        assertOldPairingResultCannotReplaceNewRefusal(CompanionPairingState.PAIRED_LOCAL)
    }

    @Test fun oldBothPairingResultCannotReplaceNewRefusal() {
        assertOldPairingResultCannotReplaceNewRefusal(CompanionPairingState.PAIRED_BOTH)
    }

    private fun assertOldPairingResultCannotReplaceNewRefusal(previousState: CompanionPairingState) {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val previousOrigin = f.last().exchangeId.toLong()
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val previous = CompanionPairingResult(
            previousState, peerShortId = 0x34ab, originExchangeId = previousOrigin,
            originSessionNonce = f.nonce.toLong(), revision = 5,
        )
        f.pairingStatus(previous)
        assertEquals(previous, assertIs<BoardPairingState.Result>(f.pairingState()).result)
        assertFalse(assertIs<BoardPairingState.Result>(f.pairingState()).historical)

        assertTrue(f.runtime.submitAction(pairingRequest()))
        val refusedOrigin = f.last().exchangeId
        assertNotEquals(previousOrigin, refusedOrigin.toLong())
        val refusal = CompanionActionResult(
            CompanionActionKind.START_ENROLLMENT,
            disposition = CompanionActionDisposition.REJECTED,
            rejectReason = CompanionActionRejectReason.BUSY,
        )
        f.respond(0x82, checkNotNull(CompanionSemanticCodec.encodeActionResult(refusal).value))
        val rejected = BoardPairingState.Rejected(CompanionActionRejectReason.BUSY)
        assertEquals(rejected, f.pairingState())
        val pollDelay = if (previousState == CompanionPairingState.PAIRED_LOCAL)
            PAIRING_STATUS_REFRESH_INTERVAL_MILLIS else STATUS_REFRESH_INTERVAL_MILLIS
        val writesBeforePoll = f.gatt.commands.size
        f.scheduler.advanceBy(pollDelay)
        assertEquals(writesBeforePoll + 1, f.gatt.commands.size)
        assertEquals(1, f.last().kind)
        assertTrue(f.last().exchangeId > refusedOrigin)
        assertContentEquals(CompanionSemanticCodec.encodePairingSnapshotRequest(), f.last().payload)
        assertEquals(rejected, f.pairingState())
        // This fresh read's envelope is current; only the pairing result origin belongs to E1.
        f.pairingStatus(previous)
        assertEquals(rejected, f.pairingState(), "Old success must not become the result of a refused new request")
    }

    @Test fun pairingStatusRejectsWrongAttemptAndStaleOrConflictingRevisions() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val origin = f.last().exchangeId.toLong()
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val valid = CompanionPairingResult(
            CompanionPairingState.PAIRED_BOTH, peerShortId = 0x34ab,
            originExchangeId = origin, originSessionNonce = f.nonce.toLong(), revision = 5,
        )
        f.pairingStatus(valid.copy(originExchangeId = origin + 1))
        f.pairingStatus(valid.copy(originSessionNonce = f.nonce.toLong() + 1))
        assertIs<BoardPairingState.Ready>(f.pairingState())
        f.pairingStatus(valid)
        assertEquals(valid, assertIs<BoardPairingState.Result>(f.pairingState()).result)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS)
        f.pairingStatus(valid.copy(state = CompanionPairingState.PAIRED_LOCAL))
        f.pairingStatus(valid.copy(revision = 4))
        assertEquals(valid, assertIs<BoardPairingState.Result>(f.pairingState()).result)
        f.pairingStatus(CompanionPairingResult(CompanionPairingState.NONE, revision = 6))
        assertEquals(BoardPairingState.Available, f.pairingState())
        // A late extended indication cannot claim a newer attempt or interrupt the link.
        f.pairingStatus(valid)
        assertEquals(BoardPairingState.Available, f.pairingState())
    }

    @Test fun pairingStatusReadsAuthorizedHistoryAndFallsBackOnUnansweredOptionalQuery() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        f.pairingStatus(CompanionPairingResult(
            CompanionPairingState.CANCELLED, CompanionPairingReason.REQUEST_ENDED,
            originExchangeId = 900, originSessionNonce = 888, revision = 2,
        ))
        assertTrue(assertIs<BoardPairingState.Result>(f.pairingState()).historical)
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS)
        f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS)
        assertEquals(BoardPairingState.Unknown, f.pairingState())
        f.scheduler.advanceBy(STATUS_REFRESH_INTERVAL_MILLIS)
        assertContentEquals(CompanionSemanticCodec.encodeSnapshotRequest(), f.last().payload)
        f.statusReply(f.readySession().snapshot)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
    }

    @Test fun incompletePairingAllowsOnlyANewExplicitStartWithoutReplayingOldAdmission() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val incomplete = CompanionPairingResult(
            CompanionPairingState.INCOMPLETE, originExchangeId = 900,
            originSessionNonce = 888, revision = 2,
        )
        f.pairingStatus(incomplete)
        assertEquals(incomplete, assertIs<BoardPairingState.Result>(f.pairingState()).result)
        val before = f.gatt.commands.size
        f.scheduler.advanceBy(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
        assertEquals(before, f.gatt.commands.size)
        assertFalse(checkNotNull(f.pairingState()).isBusy(f.now))
        assertTrue(f.runtime.submitAction(pairingRequest()))
        assertEquals(before + 1, f.gatt.commands.size)
        assertEquals(pairingRequest(), CompanionSemanticCodec.decodeActionRequest(f.last().payload).value)
        assertEquals(BoardPairingState.Waiting, f.pairingState())
        assertFalse(f.runtime.submitAction(pairingRequest()))
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        assertIs<BoardPairingState.Ready>(f.pairingState())
    }

    @Test fun pairingStatusStaysOffWithoutDescriptorAndNeverUsesCountdownAsResult() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        f.now += BOARD_PAIRING_WINDOW_MILLIS
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        assertContentEquals(CompanionSemanticCodec.encodeSnapshotRequest(), f.last().payload)
        f.statusReply(f.readySession().snapshot)
        assertIs<BoardPairingState.Ready>(f.pairingState())
        assertFalse(checkNotNull(f.pairingState()).isBusy(f.now))
    }

    /** I-504 (bench 2026-12-23): board B restarted, the S24 reconnected, and the group chat lost its earlier texts. */
    @Test fun aSavedBoardsReconnectKeepsTheGroupChatAndOnlyANewSetupClearsIt() {
        fun store() = V1GroupChatStore { 1_000_000L }.also {
            it.restarted(7u)
            assertNotNull(it.received(7u, 1u, 5uL, "0102030405060708", 2u, "T1", 0, false))
        }
        val kept = store()
        val f = ConfigurationFixture(profile = 5, groupStore = kept)
        assertEquals(listOf("T1"), kept.messages.map { it.text })
        f.gatt.emit(BleGattEvent.Disconnected)
        f.scheduler.runNext()
        f.negotiate(18u)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        assertEquals(listOf("T1"), kept.messages.map { it.text })
        // The board restarted: it offers T1 again (shown once) and then T2, which is notified as new.
        kept.restarted(8u)
        assertNull(kept.received(8u, 1u, 5uL, "0102030405060708", 2u, "T1", 0, false))
        assertNotNull(kept.received(8u, 2u, 5uL, "0102030405060708", 3u, "T2", 0, false))
        assertFalse(kept.catchingUp)
        assertEquals(listOf("T1", "T2"), kept.messages.map { it.text })
        // Add device (I-214): the device may be another one, so its conversation starts empty.
        val cleared = store()
        ConfigurationFixture(profile = 5, firstSetup = true, groupStore = cleared)
        assertTrue(cleared.messages.isEmpty())
    }

    @Test fun pairingReconnectReadsFreshHistoryWithoutReplayingStartOrAcceptingOldCallbacks() {
        val f = ConfigurationFixture(profile = 5, pairingResults = true)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val origin = f.last().exchangeId.toLong()
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        val old = f.gatt
        old.emit(BleGattEvent.Disconnected)
        f.scheduler.runNext()
        f.facade.connections.last().pairingResultSupported = true
        f.negotiate(18u); f.name(); f.clock()
        assertEquals(BoardPairingState.Available, f.pairingState())
        f.runtime.setStatusRefreshForeground(true)
        f.scheduler.advanceBy(0)
        val result = CompanionPairingResult(
            CompanionPairingState.PAIRED_BOTH, peerShortId = 0x12ef,
            originExchangeId = origin, originSessionNonce = 17, revision = 2,
        )
        val stalePayload = checkNotNull(CompanionSemanticCodec.encodePairingStatusSnapshot(
            CompanionPairingStatusSnapshot(f.readySession().snapshot, result),
        ).value)
        old.emitStale(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
            CompanionConfigurationFrame(0x81, 17u, f.last().exchangeId, stalePayload, 5),
        ))))
        assertEquals(BoardPairingState.Available, f.pairingState())
        f.pairingStatus(result)
        val actual = assertIs<BoardPairingState.Result>(f.pairingState())
        assertTrue(actual.historical)
        assertEquals(result, actual.result)
        val starts = f.facade.connections.last().commands.mapNotNull { f.codec.decodeFrame(it, 5) }
            .count { it.kind == 2 }
        assertEquals(0, starts)
    }

    @Test fun boardPairingWritesExactSelectedFrameAndWaitsForAdmittedResult() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        assertEquals(BoardPairingState.Available, f.pairingState())
        assertTrue(f.runtime.submitAction(pairingRequest()))
        assertEquals(BoardPairingState.Waiting, f.pairingState())
        val frame = f.last()
        assertEquals(5, frame.minorVersion)
        assertEquals(2, frame.kind)
        assertEquals(f.nonce, frame.sessionNonce)
        assertContentEquals(byteArrayOf(1, 0x40, 0xe2.toByte(), 1), frame.payload.copyOfRange(16, 20))
        val count = f.gatt.commands.size
        assertFalse(f.runtime.submitAction(pairingRequest()))
        assertEquals(count, f.gatt.commands.size)

        f.now += 500
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        val deadline = 100 + BOARD_PAIRING_WINDOW_MILLIS
        assertEquals(deadline, (f.pairingState() as BoardPairingState.Ready).deadlineMillis)
        f.now = deadline - 1
        assertFalse(f.runtime.submitAction(pairingRequest()))
        assertEquals(count, f.gatt.commands.size)
        f.now = deadline
        assertTrue(f.runtime.submitAction(pairingRequest()))
        assertEquals(count + 1, f.gatt.commands.size)
    }

    @Test fun boardPairingExposesOnlyCorrelatedExplicitRejections() {
        val f = ConfigurationFixture(profile = 5)
        f.name(); f.clock()
        val rejections = listOf(
            7 to CompanionActionRejectReason.BUSY,
            5 to CompanionActionRejectReason.POLICY_DENIED,
            3 to CompanionActionRejectReason.UNAVAILABLE,
        )
        fun rejectedPayload(reason: Int) =
            byteArrayOf(0x4f, 0x54, 0x52, 0x30, 0, 0, 3, reason.toByte(), 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)

        for ((wireReason, reason) in rejections) {
            assertTrue(f.runtime.submitAction(pairingRequest()))
            val sent = f.gatt.commands.size
            f.respond(0x82, rejectedPayload(wireReason))
            assertEquals(BoardPairingState.Rejected(reason), f.pairingState())
            assertEquals(sent, f.gatt.commands.size)
        }
        assertTrue(f.runtime.submitAction(pairingRequest()))
        f.respond(0x82, rejectedPayload(7), f.last().exchangeId - 1u)
        assertNull(f.pairingState())
        assertIs<BleRuntimeState.Failed>(f.runtime.state)
    }

    @Test fun boardPairingRefusesBusyLaneLegacyAndDisconnectedAndDoesNotRetryOnSilence() {
        val f = ConfigurationFixture(profile = 5)
        val count = f.gatt.commands.size
        assertFalse(f.runtime.submitAction(pairingRequest())) // Automatic configuration owns the lane.
        assertEquals(count, f.gatt.commands.size)
        f.name(); f.clock()
        assertTrue(f.runtime.submitAction(pairingRequest()))
        val sent = f.gatt.commands.size
        f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS)
        assertNull(f.pairingState())
        assertEquals(sent, f.gatt.commands.size)
        assertFalse(f.runtime.submitAction(pairingRequest()))
        f.runtime.disconnect()
        f.pairingResult(CompanionActionDisposition.ADMITTED, stale = true)
        assertNull(f.pairingState())
        assertFalse(f.runtime.submitAction(pairingRequest()))
        assertEquals(sent, f.gatt.commands.size)

        val legacy = ConfigurationFixture(profile = 3)
        legacy.name(); legacy.clock()
        val legacyCount = legacy.gatt.commands.size
        assertNull(legacy.pairingState())
        assertFalse(legacy.runtime.submitAction(pairingRequest()))
        assertEquals(legacyCount, legacy.gatt.commands.size)
    }

    @Test fun publicProfileTraversesProtectedRuntimeAndLosesOldIndicationsWithoutRetry() {
        val f=ConfigurationFixture(profile=5);f.name();f.clock()
        fun state()=assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration
        assertTrue(state().publicProfileAvailable)
        assertFalse(f.runtime.readPublicProfile()) // Region readback is still missing.
        assertTrue(f.runtime.readRadioRegion())
        f.respond(0x88,checkNotNull(f.codec.encodeRegion(io.github.nbjelanovic.otprotocol.CompanionRegionPayload(0x81,revision=1u,selectionId=12))))
        val codec=io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec
        fun payload(kind:Int,revision:ULong=0u,name:String="",visible:Boolean=true)=checkNotNull(codec.encode(
            io.github.nbjelanovic.otprotocol.CompanionPublicProfilePayload(kind,revision=revision,name=name,visible=visible)))
        assertTrue(f.runtime.readPublicProfile());assertEquals(8,f.last().kind)
        f.respond(0x8a,payload(0x81))
        assertEquals(0uL,state().publicRevision);assertEquals(false,state().publiclyDiscoverable)  // I-407: no name
        assertTrue(f.runtime.writePublicProfile("Rider",false));assertNull(state().publicRevision)
        val mutation=f.last();val requested=checkNotNull(codec.decode(mutation.payload))
        assertEquals("Rider",requested.name);assertFalse(requested.visible)
        f.respond(0x8a,payload(0x82,1u,"Rider",false),mutation.exchangeId)
        assertEquals("Rider",state().publicName);assertEquals(false,state().publiclyDiscoverable)
        assertTrue(f.runtime.readPublicProfile());val stale=f.last().exchangeId
        val count=f.gatt.commands.size;f.scheduler.advanceBy(6_000)
        assertNull(state().publicRevision);assertFalse(state().busy);assertEquals(count,f.gatt.commands.size)
        assertTrue(f.runtime.readPublicProfile());val current=f.last().exchangeId
        f.respond(0x8a,payload(0x81,1u,"Late",true),stale)
        assertNull(state().publicName);assertTrue(state().busy)
        f.respond(0x8a,payload(0x81,1u,"Rider",false),current)
        assertEquals("Rider",state().publicName)
        // Disconnect invalidates the old GATT observer even when it bypasses the fixture gate.
        f.runtime.disconnect();val closedCount=f.gatt.commands.size
        f.gatt.emitStale(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(0x8a,17u,current,payload(0x81,2u,"Old",true),5)))))
        assertFalse(f.runtime.state is BleRuntimeState.Ready)
        assertFalse(f.runtime.writePublicProfile("Old",true));assertEquals(closedCount,f.gatt.commands.size)
        val next=ConfigurationFixture(profile=5);next.name();next.clock()
        assertNull(assertIs<BleRuntimeState.Ready>(next.runtime.state).session.configuration.publicRevision)
        assertFalse(next.runtime.writePublicProfile("Rider",false))
        next.runtime.close();f.runtime.close()
    }

    @Test
    fun supportRegionRequiresCurrentReadAfterPendingUncertainAndAppliedWrite() {
        val f = ConfigurationFixture(withController = true)
        f.name("private-runtime-name-sentinel"); f.clock()
        fun projection() = V1SupportRegionProjector.from(checkNotNull(f.controller).state)
        assertNull(projection())
        assertTrue(f.runtime.readRadioRegion())
        val first = f.last().exchangeId
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))))
        assertEquals(V1RadioRegion.US915, projection())

        assertTrue(f.runtime.readRadioRegion())
        val current = f.last().exchangeId
        assertNull(projection())
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))), first)
        assertNull(projection())
        f.gatt.emit(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
            CompanionConfigurationFrame(0x88, 18u, current,
                checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 6u, selectionId = 1))), 3)))))
        assertNull(projection())
        assertTrue(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.busy)
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 6u, selectionId = 1))))
        assertEquals(V1RadioRegion.US915, projection())

        assertTrue(f.runtime.writeRadioRegion(1)); assertNull(projection())
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x82, revision = 7u, selectionId = 1))))
        assertEquals(1, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.regionSelectionId)
        assertNull(projection()) // APPLIED has no current READ revision.
        assertTrue(f.runtime.readRadioRegion())
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 7u, selectionId = 13))))
        assertNull(projection()) // Invalid response retains no readback proof.
        assertTrue(f.runtime.readRadioRegion())
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 7u, selectionId = 1))))
        assertEquals(V1RadioRegion.US915, projection())
        f.runtime.close()
    }

    @Test
    fun supportRegionTimeoutAndUncertainDispatchNeverReuseTheRetainedChoiceOrRetry() {
        val f = ConfigurationFixture(withController = true)
        f.name(); f.clock()
        fun projection() = V1SupportRegionProjector.from(checkNotNull(f.controller).state)
        fun readBack() {
            assertTrue(f.runtime.readRadioRegion())
            f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))))
            assertEquals(V1RadioRegion.US915, projection())
        }
        listOf(false, true).forEach { write ->
            readBack()
            assertTrue(if (write) f.runtime.writeRadioRegion(1) else f.runtime.readRadioRegion())
            val exchange = f.last().exchangeId
            val count = f.gatt.commands.size
            assertNull(projection())
            f.scheduler.advanceBy(6000)
            assertNull(projection())
            assertEquals(1, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.regionSelectionId)
            assertEquals(count, f.gatt.commands.size)
            f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(if (write) 0x82 else 0x81,
                revision = if (write) 6u else 5u, selectionId = 1))), exchange)
            assertNull(projection()); assertEquals(count, f.gatt.commands.size)
        }
        readBack()
        f.gatt.writeResult = false
        val count = f.gatt.commands.size
        assertFalse(f.runtime.writeRadioRegion(1))
        assertNull(projection()); assertEquals(count + 1, f.gatt.commands.size)
        assertFalse(f.runtime.writeRadioRegion(1)); assertEquals(count + 1, f.gatt.commands.size)
        f.runtime.close()
    }

    @Test
    fun supportRegionIsInvalidatedByDisconnectStopCloseAndResetRequest() {
        listOf("disconnect", "stop", "close", "reset").forEach { action ->
            val f = ConfigurationFixture(withSessionOwner = true)
            val owner = checkNotNull(f.owner)
            f.name(); f.clock()
            assertTrue(f.runtime.readRadioRegion())
            f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))))
            fun projection() = V1SupportRegionProjector.from(owner.state)
            assertEquals(V1RadioRegion.US915, projection())
            val oldExchange = f.last().exchangeId
            when (action) {
                "disconnect" -> owner.disconnect()
                "stop" -> checkNotNull(f.controller).onLifecycleStop()
                "close" -> owner.close()
                else -> {
                    assertTrue(f.runtime.submitFactoryReset())
                    assertIs<BleRuntimeState.FactoryResetRequesting>(f.runtime.state)
                }
            }
            assertNull(projection(), action)
            f.gatt.emitStale(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
                CompanionConfigurationFrame(0x88, 17u, oldExchange,
                    checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))), 3)))))
            assertNull(projection(), action)
            owner.close()
        }
    }

    @Test
    fun supportRegionReconnectRejectsReleasedGattEvenWhenBootNonceIsReused() {
        val f = ConfigurationFixture(withController = true)
        f.name(); f.clock()
        assertTrue(f.runtime.readRadioRegion())
        f.respond(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))))
        fun projection() = V1SupportRegionProjector.from(checkNotNull(f.controller).state)
        assertEquals(V1RadioRegion.US915, projection())
        val oldOwner = assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.editorSessionId
        assertTrue(f.runtime.readRadioRegion())
        val late = checkNotNull(f.codec.encodeFrame(CompanionConfigurationFrame(0x88, 17u, f.last().exchangeId,
            checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81, revision = 5u, selectionId = 1))), 3)))
        f.gatt.emit(BleGattEvent.Disconnected)
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state); assertNull(projection())
        f.gatt.emitStale(BleGattEvent.StreamIndication(late)); assertNull(projection())
        f.scheduler.runNext()
        val next = f.facade.connections.last()
        next.emit(BleGattEvent.ProfileReady)
        next.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        next.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        next.emit(BleGattEvent.StreamIndicationsSubscribed)
        next.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        next.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(17)))
        next.emit(BleGattEvent.ProtectedProtocolInfoRead(checkNotNull(f.codec.encodeInfo(
            io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo(0xff, minorVersion = 3)))))
        val request = checkNotNull(f.codec.decodeFrame(next.commands.last(), 3))
        val payload = checkNotNull(CompanionProtocolCodec.decodeFragment(snapshotEnvelope(17, 1)).value).payload
        next.emit(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
            CompanionConfigurationFrame(0x81, 17u, request.exchangeId, payload, 3)))))
        val fresh = assertIs<BleRuntimeState.Ready>(f.runtime.state).session
        assertEquals(17, fresh.sessionNonce)
        assertTrue(fresh.configuration.editorSessionId != oldOwner)
        assertNull(fresh.configuration.regionRevision); assertNull(projection())
        val commands = next.commands.size
        f.gatt.emitStale(BleGattEvent.StreamIndication(late))
        assertNull(projection()); assertEquals(commands, next.commands.size)
        assertEquals(fresh.configuration,
            assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration)
        fun respondNext(kind: Int, bytes: ByteArray) {
            val exchange = checkNotNull(f.codec.decodeFrame(next.commands.last(), 3)).exchangeId
            next.emit(BleGattEvent.StreamIndication(checkNotNull(f.codec.encodeFrame(
                CompanionConfigurationFrame(kind, 17u, exchange, bytes, 3)))))
        }
        respondNext(0x86, checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT))))
        respondNext(0x87, checkNotNull(f.codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(2, challenge = 12u))))
        respondNext(0x87, checkNotNull(f.codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(4, challenge = 12u))))
        assertTrue(f.runtime.readRadioRegion())
        respondNext(0x88, checkNotNull(f.codec.encodeRegion(CompanionRegionPayload(0x81))))
        assertTrue(f.runtime.readRadioRegion())
        assertEquals(checkNotNull(f.codec.decodeFrame(late, 3)).exchangeId,
            checkNotNull(f.codec.decodeFrame(next.commands.last(), 3)).exchangeId)
        f.gatt.emitStale(BleGattEvent.StreamIndication(late))
        assertNull(projection())
        assertTrue(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.busy)
        next.emit(BleGattEvent.StreamIndication(late))
        assertEquals(V1RadioRegion.US915, projection())
        f.runtime.close()
    }

    private fun packetFixture(): ConfigurationFixture = ConfigurationFixture(profile=6,packetOptIn=true).also { it.name();it.clock() }
    private fun ConfigurationFixture.packetEvent(id: UInt, state: Int, receipt: ULong=100u,
        kind: Int=1, reason: Int=0, exchange: UInt=1u, generation: ULong=99u,
        nonce: UInt=this.nonce, detail: Int=1) {
        val event=io.github.nbjelanovic.otprotocol.CompanionRadioEvent(kind,if(kind in 1..2) detail else 0,
            if(kind in 1..2) receipt else 0u,generation,state,reason,
            if(kind==1) this.nonce else 0u,if(kind==1) exchange else 0u)
        val wire=checkNotNull(io.github.nbjelanovic.otprotocol.CompanionRadioEventCodec.encodeRecord(
            io.github.nbjelanovic.otprotocol.CompanionRadioEventRecord(nonce,id,event),allowProfile06=true))
        val lease=facade.connections.last()
        if(lease.closed) lease.emitStale(BleGattEvent.StreamIndication(wire)) else lease.emit(BleGattEvent.StreamIndication(wire))
    }
    private fun ConfigurationFixture.packetResult(id:UInt=last().exchangeId,
        disposition:CompanionActionDisposition=CompanionActionDisposition.QUEUED) {
        val result=CompanionActionResult(kind=CompanionActionKind.QUICK_STATUS,disposition=disposition,
            rejectReason=if(disposition==CompanionActionDisposition.REJECTED) CompanionActionRejectReason.POLICY_DENIED else CompanionActionRejectReason.NONE,
            quickStatus=CompanionQuickStatus.OK)
        respond(0x82,checkNotNull(CompanionSemanticCodec.encodeActionResult(result).value),id)
    }

    @Test fun packetProfileRequiresExplicitOptInAndIndependentAdmission() {
        assertIs<BleRuntimeState.Failed>(ConfigurationFixture(profile=6).runtime.state)
        val missing=ConfigurationFixture(profile=6,packetOptIn=true,packetAdmission=false)
        val count=missing.gatt.commands.size
        assertFalse(missing.runtime.submitAction(quickStatus()))
        missing.packetEvent(1u,4,kind=2)
        assertEquals(count,missing.gatt.commands.size)
        assertEquals(0u,missing.runtime.packetRadioState.eventId)
        val good=packetFixture()
        assertTrue(assertIs<BleRuntimeState.Ready>(good.runtime.state).session.configuration.regionAvailable)
        assertTrue(assertIs<BleRuntimeState.Ready>(good.runtime.state).session.configuration.publicProfileAvailable)
    }
    @Test fun packetQueueTransmitAckRemainDistinctBeforeAndAfterActionResult() {
        for(early in listOf(false,true)) {
            val f=packetFixture();assertTrue(f.runtime.submitAction(quickStatus()));val id=f.last().exchangeId
            if(!early) f.packetResult(id)
            assertNull(f.runtime.packetRadioState.lastEvent)
            f.packetEvent(1u,1,exchange=id);assertEquals(1,f.runtime.packetRadioState.lastEvent?.state)
            f.packetEvent(2u,2,exchange=id);assertEquals(2,f.runtime.packetRadioState.lastEvent?.state)
            f.packetEvent(3u,3,exchange=id);assertEquals(3,f.runtime.packetRadioState.lastEvent?.state)
            if(early) f.packetResult(id)
            assertFalse(f.runtime.packetRadioState.outcomeUnknown)
            assertTrue(f.runtime.submitAction(quickStatus()))
        }
    }
    @Test fun packetAuthorityMismatchAndRevocationRefuseBeforeWrite() {
        val transforms:List<(BlePacketAuthority)->BlePacketAuthority?> = listOf(
            {null},{it.copy(admitted=false)},{it.copy(radioArmed=false)},{it.copy(expiresAtMillis=100)},
            {it.copy(peer="other")},{it.copy(group=23u)},{it.copy(admittedSession=23u)},
            {it.copy(deviceGeneration=100u)},{it.copy(nonce=18u)},{it.copy(callbackGeneration=it.callbackGeneration+1)})
        for(transform in transforms) {
            val f=packetFixture();val count=f.gatt.commands.size;f.proofTransform=transform
            assertFalse(f.runtime.submitAction(quickStatus()));assertEquals(count,f.gatt.commands.size)
            assertEquals(0u,f.runtime.packetRadioState.eventId)
            val expected=f.last().exchangeId+1u
            f.proofTransform={it};assertTrue(f.runtime.submitAction(quickStatus()))
            assertEquals(expected,f.last().exchangeId)
        }
    }
    @Test fun packetProviderReentrancyAndAuthorityChangeDuringHandoffFailClosed() {
        val f=packetFixture();var attempted=false
        f.proofHook={if(!attempted) {attempted=true;assertFalse(f.runtime.submitAction(quickStatus()))}}
        assertTrue(f.runtime.submitAction(quickStatus()));assertTrue(attempted)
        val g=packetFixture();val count=g.gatt.commands.size
        g.gatt.onCommand={g.proofTransform={it.copy(admitted=false)}}
        assertFalse(g.runtime.submitAction(quickStatus()));assertEquals(count+1,g.gatt.commands.size)
        assertTrue(g.runtime.packetRadioState.outcomeUnknown);assertTrue(g.gatt.closed)
    }
    @Test fun packetSynchronousEventsBeforeResultAndFalseReturnKeepExactOutcome() {
        val f=packetFixture()
        f.gatt.onCommand={val id=f.last().exchangeId;f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id);f.packetResult(id)}
        assertTrue(f.runtime.submitAction(quickStatus()));assertEquals(3,f.runtime.packetRadioState.lastEvent?.state)
        val g=packetFixture();g.gatt.writeResult=false
        assertFalse(g.runtime.submitAction(quickStatus()));assertTrue(g.runtime.packetRadioState.outcomeUnknown)
        assertTrue(g.gatt.closed)
    }
    @Test fun packetDuplicateAndWrongOriginOrGenerationCannotMutateCursor() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.packetEvent(1u,1,exchange=id);val saved=f.runtime.packetRadioState
        f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id,generation=100u)
        f.packetEvent(2u,2,exchange=id+1u);f.packetEvent(2u,2,exchange=id,nonce=18u)
        assertEquals(saved,f.runtime.packetRadioState)
        f.packetResult(id);f.packetResult(id);assertIs<BleRuntimeState.Ready>(f.runtime.state)
        f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id)
        f.packetEvent(4u,2,exchange=id);assertEquals(3u,f.runtime.packetRadioState.eventId)
    }
    @Test fun packetRejectionAndContradictionRetireAndPreserveResult() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());f.packetResult(disposition=CompanionActionDisposition.REJECTED)
        assertTrue(f.gatt.closed);assertEquals(CompanionActionDisposition.REJECTED,f.runtime.packetRadioState.lastActionResult?.disposition)
        assertFalse(f.runtime.packetRadioState.outcomeUnknown)
        val g=packetFixture();g.runtime.submitAction(quickStatus());val id=g.last().exchangeId
        g.packetEvent(1u,1,exchange=id);g.packetResult(id,CompanionActionDisposition.REJECTED)
        assertTrue(g.gatt.closed);assertTrue(g.runtime.packetRadioState.outcomeUnknown)
    }
    @Test fun packetCancelTimeoutAndLifecycleInterruptionNeverResend() {
        for(stop in 0..3) {
            val f=packetFixture();assertFalse(f.runtime.cancelPacketOperation())
            f.runtime.submitAction(quickStatus());f.packetResult();val count=f.gatt.commands.size
            when(stop) {0->assertTrue(f.runtime.cancelPacketOperation());1->f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS);2->f.runtime.onLifecycleStop();else->f.runtime.close()}
            assertTrue(f.runtime.packetRadioState.outcomeUnknown);assertEquals(count,f.gatt.commands.size);assertTrue(f.gatt.closed)
        }
    }
    @Test fun packetGapAndTransportExpiryRetireWithoutRadioCommand() {
        for(pair in listOf(4 to 9,3 to 8,3 to 7)) {
            val f=packetFixture();f.runtime.submitAction(quickStatus());val count=f.gatt.commands.size
            f.packetEvent(1u,pair.second,kind=pair.first,reason=if(pair.second==8)3 else 7)
            assertTrue(f.runtime.packetRadioState.outcomeUnknown);assertTrue(f.gatt.closed)
            assertEquals(count,f.gatt.commands.size)
        }
    }
    @Test fun packetReceiptsAreBoundedAndEvictedReceiptCannotReappear() {
        val f=packetFixture()
        for(i in 1..17) f.packetEvent(i.toUInt(),4,receipt=i.toULong(),kind=2)
        assertEquals(16,f.runtime.packetRadioState.terminalEvents.size)
        assertTrue(f.runtime.packetRadioState.outcomeUnknown)
        f.packetEvent(18u,4,receipt=1u,kind=2)
        assertEquals(17u,f.runtime.packetRadioState.eventId)
    }
    @Test fun packetObserverReattachmentPreservesOwnerButReentrantSubmissionIsRefused() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.runtime.observe(null);var seen=false
        f.runtime.observe { if(it is BleRuntimeState.Ready) {seen=true;assertFalse(f.runtime.submitAction(quickStatus()))} }
        f.packetEvent(1u,1,exchange=id);assertTrue(seen);assertFalse(f.gatt.closed)
        f.runtime.close();f.gatt.emitStale(BleGattEvent.StreamIndication(byteArrayOf(1)))
        assertIs<BleRuntimeState.Closed>(f.runtime.state)
    }

    @Test fun packetReconnectRequiresFreshNonceAndRetainsSameGenerationReplayFence() {
        val f=packetFixture()
        for(i in 1..17) f.packetEvent(i.toUInt(),4,receipt=i.toULong(),kind=2)
        val old=f.gatt;old.emit(BleGattEvent.Disconnected);f.scheduler.runNext();f.negotiate(18u);f.name();f.clock()
        old.emitStale(BleGattEvent.StreamIndication(byteArrayOf(1)))
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        f.packetEvent(1u,4,receipt=1u,kind=2)
        assertEquals(17u,f.runtime.packetRadioState.eventId) // no accepted event on new lease yet
        f.packetEvent(1u,4,receipt=18u,kind=2);assertEquals(18uL,f.runtime.packetRadioState.lastEvent?.receipt)
        f.facade.connections.last().emit(BleGattEvent.Disconnected);f.scheduler.runNext();f.negotiate(18u)
        assertIs<BleRuntimeState.Failed>(f.runtime.state)
    }
    @Test fun packetClockReentryAndPreHandoffRevocationRetireWithoutSending() {
        val f=packetFixture();var attempted=false
        f.clockHook={if(!attempted) {attempted=true;assertFalse(f.runtime.submitAction(quickStatus()))}}
        assertTrue(f.runtime.submitAction(quickStatus()));assertTrue(attempted)
        val g=packetFixture();val count=g.gatt.commands.size;var checks=0
        g.proofTransform={proof->checks++;if(checks==3) proof.copy(admitted=false) else proof}
        assertFalse(g.runtime.submitAction(quickStatus()));assertEquals(count,g.gatt.commands.size);assertTrue(g.gatt.closed)
        assertFalse(g.runtime.packetRadioState.outcomeUnknown)
    }
    @Test fun packetLateContradictoryRejectionAndCompletedCancellationAreBounded() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.packetResult(id);f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id)
        assertFalse(f.runtime.cancelPacketOperation());assertFalse(f.gatt.closed)
        f.packetResult(id,CompanionActionDisposition.REJECTED)
        assertTrue(f.gatt.closed);assertTrue(f.runtime.packetRadioState.outcomeUnknown)
        val g=packetFixture();g.runtime.submitAction(quickStatus());val next=g.last().exchangeId
        g.packetEvent(1u,1,exchange=next);g.packetEvent(2u,4,kind=2,receipt=101u)
        g.packetResult(next,CompanionActionDisposition.REJECTED)
        assertTrue(g.runtime.packetRadioState.outcomeUnknown)
    }
    @Test fun packetEventMutationRechecksAuthorityAndMalformedEventIsAtomic() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.packetEvent(1u,1,exchange=id);val before=f.runtime.packetRadioState
        val wire=checkNotNull(io.github.nbjelanovic.otprotocol.CompanionRadioEventCodec.encodeRecord(
            io.github.nbjelanovic.otprotocol.CompanionRadioEventRecord(17u,2u,
                io.github.nbjelanovic.otprotocol.CompanionRadioEvent(1,1,100u,99u,2,0,17u,id)),allowProfile06=true))
        wire[46]=1 // reserved OTE0 byte26
        f.gatt.emit(BleGattEvent.StreamIndication(wire));assertEquals(before,f.runtime.packetRadioState)
        f.proofTransform={it.copy(admitted=false)};f.packetEvent(2u,2,exchange=id)
        assertEquals(1u,f.runtime.packetRadioState.eventId);assertTrue(f.runtime.packetRadioState.outcomeUnknown);assertTrue(f.gatt.closed)
    }
    @Test fun packetServiceOwnerReattachmentPreservesWorkAndDestructionInvalidates() {
        val f=ConfigurationFixture(profile=6,packetOptIn=true,withSessionOwner=true);f.name();f.clock()
        val owner=checkNotNull(f.owner);assertTrue(owner.submitAction(quickStatus()));val id=f.last().exchangeId
        var observed=0;val first=checkNotNull(owner.observe{observed++});first.close()
        val second=checkNotNull(owner.observe{observed++});f.packetEvent(1u,1,exchange=id)
        assertTrue(observed>=2);assertFalse(f.gatt.closed);second.close();val count=f.gatt.commands.size
        owner.close();assertTrue(f.gatt.closed);assertTrue(f.runtime.packetRadioState.outcomeUnknown)
        assertFalse(owner.submitAction(quickStatus()));assertEquals(count,f.gatt.commands.size)
    }

    @Test fun packetPlatformThrowAfterHandoffRetiresAsUnknownWithoutResend() {
        val f=packetFixture();val count=f.gatt.commands.size;f.gatt.throwOnWrite=true
        assertFalse(f.runtime.submitAction(quickStatus()));assertEquals(count+1,f.gatt.commands.size)
        assertTrue(f.gatt.closed);assertTrue(f.runtime.packetRadioState.outcomeUnknown)
    }

    @Test fun packetSynchronousRejectionAndTerminalClosePreserveObservedOutcome() {
        val f=packetFixture();f.gatt.onCommand={f.packetResult(disposition=CompanionActionDisposition.REJECTED)}
        assertFalse(f.runtime.submitAction(quickStatus()));assertTrue(f.gatt.closed)
        assertEquals(CompanionActionDisposition.REJECTED,f.runtime.packetRadioState.lastActionResult?.disposition)
        assertFalse(f.runtime.packetRadioState.outcomeUnknown)
        assertEquals(BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION,f.runtime.packetDelivery.currentRequest?.phase)
        assertFalse(assertNotNull(f.runtime.packetDelivery.currentRequest).currentAttachment)
        val g=packetFixture();g.gatt.onCommand={
            val id=g.last().exchangeId;g.packetEvent(1u,1,exchange=id);g.packetEvent(2u,2,exchange=id);g.packetEvent(3u,3,exchange=id)
            g.packetResult(id);g.runtime.close()
        }
        assertFalse(g.runtime.submitAction(quickStatus()));assertIs<BleRuntimeState.Closed>(g.runtime.state)
        assertEquals(3,g.runtime.packetRadioState.lastEvent?.state);assertFalse(g.runtime.packetRadioState.outcomeUnknown)
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,g.runtime.packetDelivery.currentRequest?.phase)
        assertFalse(assertNotNull(g.runtime.packetDelivery.currentRequest).currentAttachment)
    }

    @Test fun packetRequestAndEventCursorsFailClosedAtExhaustion() {
        val f=ConfigurationFixture(profile=6,packetOptIn=true,firstId=0xffff_fffbL);f.name();f.clock()
        assertTrue(f.runtime.submitAction(quickStatus()));val id=f.last().exchangeId;assertEquals(UInt.MAX_VALUE,id)
        f.packetResult(id);f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id)
        val count=f.gatt.commands.size;assertFalse(f.runtime.submitAction(quickStatus()));assertEquals(count,f.gatt.commands.size)
        val g=packetFixture();g.packetEvent(UInt.MAX_VALUE,4,kind=2)
        val before=g.gatt.commands.size;assertFalse(g.runtime.submitAction(quickStatus()));assertEquals(before,g.gatt.commands.size)
        assertEquals(UInt.MAX_VALUE,g.runtime.packetRadioState.eventId)
    }

    @Test fun deliveryProjectionKeepsBothResponseOrderingsAndStagesDistinct() {
        for(earlyEvent in listOf(false,true)) {
            val f=packetFixture();assertTrue(f.runtime.submitAction(quickStatus()));val id=f.last().exchangeId
            val ref=assertNotNull(f.runtime.packetDelivery.currentRequest).reference
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.packetDelivery.currentRequest?.phase)
            if(earlyEvent) f.packetEvent(1u,1,exchange=id) else f.packetResult(id)
            assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED,f.runtime.packetDelivery.currentRequest?.phase)
            if(earlyEvent) f.packetResult(id) else f.packetEvent(1u,1,exchange=id)
            f.packetEvent(2u,2,exchange=id)
            assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED,f.runtime.packetDelivery.currentRequest?.phase)
            f.packetEvent(3u,3,exchange=id)
            assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.packetDelivery.currentRequest?.phase)
            assertSame(ref,f.runtime.packetDelivery.currentRequest?.reference)
        }
    }

    @Test fun deliverySuccessiveRequestReplacesPriorAckBeforeSynchronousCallback() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val first=f.last().exchangeId
        f.packetResult(first);f.packetEvent(1u,1,exchange=first);f.packetEvent(2u,2,exchange=first);f.packetEvent(3u,3,exchange=first)
        val old=assertNotNull(f.runtime.packetDelivery.currentRequest)
        f.gatt.onCommand={
            val current=assertNotNull(f.runtime.packetDelivery.currentRequest)
            assertNotSame(old.reference,current.reference)
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,current.phase)
            assertNull(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.lastActionResult)
            f.packetResult()
        }
        assertTrue(f.runtime.submitAction(quickStatus()))
        assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED,f.runtime.packetDelivery.currentRequest?.phase)
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,old.phase)
        val other=packetFixture();other.runtime.submitAction(quickStatus())
        assertNotEquals(old.reference,other.runtime.packetDelivery.currentRequest?.reference)
    }

    @Test fun deliveryReceivedDuplicateAndWrongOriginCannotCompleteOutbound() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        val pending=f.runtime.packetDelivery
        f.packetEvent(1u,1,exchange=id+1u);assertEquals(pending,f.runtime.packetDelivery)
        f.packetEvent(1u,4,kind=2,receipt=1u,detail=2)
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.packetDelivery.currentRequest?.phase)
        assertEquals(2,f.runtime.packetDelivery.receivedStatus?.status)
        val received=f.runtime.packetDelivery
        f.packetEvent(1u,4,kind=2,receipt=1u,detail=2);assertEquals(received,f.runtime.packetDelivery)
        f.packetEvent(2u,1,exchange=id);val queued=f.runtime.packetDelivery
        f.packetEvent(3u,2,exchange=id,generation=100u);assertEquals(queued,f.runtime.packetDelivery)
    }

    @Test fun deliveryKnownOutcomeAndPerRequestUnknownAreSeparateFromStickyGap() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.packetResult(id);f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id)
        for(i in 1..17) f.packetEvent((3+i).toUInt(),4,kind=2,receipt=(100+i).toULong())
        assertTrue(f.runtime.packetDelivery.observationGap)
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.packetDelivery.currentRequest?.phase)
        assertTrue(f.runtime.submitAction(quickStatus()))
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.packetDelivery.currentRequest?.phase)
        f.packetResult();assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED,f.runtime.packetDelivery.currentRequest?.phase)
        assertTrue(f.runtime.packetDelivery.observationGap)
        f.packetEvent(21u,9,kind=4,reason=7)
        assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,f.runtime.packetDelivery.currentRequest?.phase)
        assertFalse(assertNotNull(f.runtime.packetDelivery.currentRequest).currentAttachment)
        assertTrue(f.runtime.packetDelivery.observationGap)
    }

    @Test fun deliveryRejectionAmbiguityAndRetirementKeepExactReference() {
        val rejected=packetFixture();rejected.runtime.submitAction(quickStatus())
        val ref=rejected.runtime.packetDelivery.currentRequest?.reference
        rejected.packetResult(disposition=CompanionActionDisposition.REJECTED)
        assertEquals(BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION,rejected.runtime.packetDelivery.currentRequest?.phase)
        assertSame(ref,rejected.runtime.packetDelivery.currentRequest?.reference)
        assertFalse(assertNotNull(rejected.runtime.packetDelivery.currentRequest).currentAttachment)
        for(end in 0..3) {
            val f=packetFixture();f.runtime.submitAction(quickStatus());val request=f.runtime.packetDelivery.currentRequest?.reference
            when(end) {0->f.runtime.cancelPacketOperation();1->f.runtime.onLifecycleStop();2->f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS);else->f.runtime.close()}
            assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,f.runtime.packetDelivery.currentRequest?.phase)
            assertSame(request,f.runtime.packetDelivery.currentRequest?.reference)
            assertFalse(assertNotNull(f.runtime.packetDelivery.currentRequest).currentAttachment)
        }
        val ambiguous=packetFixture();ambiguous.gatt.writeResult=false
        assertFalse(ambiguous.runtime.submitAction(quickStatus()))
        assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,ambiguous.runtime.packetDelivery.currentRequest?.phase)
    }

    @Test fun deliveryReconnectRetiresOldReferenceAndNeverReactivatesItsSuccess() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val id=f.last().exchangeId
        f.packetResult(id);f.packetEvent(1u,1,exchange=id);f.packetEvent(2u,2,exchange=id);f.packetEvent(3u,3,exchange=id)
        val old=assertNotNull(f.runtime.packetDelivery.currentRequest);val gatt=f.gatt
        gatt.emit(BleGattEvent.Disconnected);f.scheduler.runNext();f.negotiate(18u);f.name();f.clock()
        assertFalse(assertNotNull(f.runtime.packetDelivery.currentRequest).currentAttachment)
        assertSame(old.reference,f.runtime.packetDelivery.currentRequest?.reference)
        assertTrue(f.runtime.submitAction(quickStatus()))
        val current=f.runtime.packetDelivery;assertNotSame(old.reference,current.currentRequest?.reference)
        gatt.emitStale(BleGattEvent.StreamIndication(byteArrayOf(1)))
        assertEquals(current,f.runtime.packetDelivery)
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,current.currentRequest?.phase)
        for(failure in 0..1) {
            val g=packetFixture();g.runtime.submitAction(quickStatus());val gid=g.last().exchangeId
            g.packetResult(gid);g.packetEvent(1u,1,exchange=gid);g.packetEvent(2u,2,exchange=gid);g.packetEvent(3u,3,exchange=gid)
            g.gatt.emit(BleGattEvent.Disconnected);g.scheduler.runNext();g.negotiate(18u)
            val retained=g.runtime.packetDelivery.currentRequest
            if(failure==0) {g.name();g.clock();g.packetEvent(1u,8,kind=3,reason=3)}
            else {g.proofTransform={it.copy(admitted=false)};g.scheduler.advanceBy(6000)}
            assertEquals(retained,g.runtime.packetDelivery.currentRequest)
            assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,retained?.phase)
            assertFalse(assertNotNull(retained).currentAttachment)
        }
    }

    @Test fun deliveryPreHandoffObserverCloseProducesNoWriteOrRfUncertainty() {
        val f=packetFixture();val writes=f.gatt.commands.size
        f.runtime.observe { if(f.runtime.packetDelivery.currentRequest?.phase==BlePacketDeliveryPhase.AWAITING_ACCEPTANCE) f.runtime.close() }
        assertFalse(f.runtime.submitAction(quickStatus()));assertEquals(writes,f.gatt.commands.size)
        assertEquals(BlePacketDeliveryPhase.NOT_SENT,f.runtime.packetDelivery.currentRequest?.phase)
        assertFalse(assertNotNull(f.runtime.packetDelivery.currentRequest).currentAttachment)
        val disabled=ConfigurationFixture();assertEquals(BlePacketDeliveryObservation(),disabled.runtime.packetDelivery)
    }

    @Test fun deliveryProjectionDiagnosticsAreRedactedAndSnapshotsDoNotChange() {
        val f=packetFixture();f.runtime.submitAction(quickStatus());val old=f.runtime.packetDelivery
        val id=f.last().exchangeId;f.packetEvent(1u,1,exchange=id)
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,old.currentRequest?.phase)
        val text=listOf(old.toString(),old.currentRequest.toString(),old.currentRequest?.reference.toString()).joinToString()
        for(secret in listOf("opaque-test-token","nonce=","exchange=","deviceGeneration=","admittedSession=","group=")) assertFalse(text.contains(secret))
        assertEquals("BlePacketRequestReference(redacted)",old.currentRequest?.reference.toString())
    }

    private fun fixedStatusFixture() = ConfigurationFixture(profile=6,packetOptIn=true,wireAuthority=true).also { it.name();it.clock() }

    @Test fun fixedComposerUsesCompletedRealWireAdapterForAllFourStatuses() {
        for (status in CompanionQuickStatus.entries) {
            val f=fixedStatusFixture()
            val recipient=assertNotNull(f.runtime.quickStatusState().recipient)
            val before=f.gatt.commands.size
            assertTrue(f.runtime.submitQuickStatus(recipient,status))
            assertEquals(before+1,f.gatt.commands.size)
            assertEquals(20,f.last().payload.size)
            assertEquals(status,CompanionSemanticCodec.decodeActionRequest(f.last().payload).value?.quickStatus)
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.quickStatusState().outbound)
            assertFalse(f.runtime.submitQuickStatus(recipient,status)) // no plaintext queue or duplicate pending request
            f.runtime.close()
        }
    }
    @Test fun fixedComposerRejectsForeignRetiredExpiredAndRevokedRecipientsWithoutWrites() {
        val a=fixedStatusFixture();val b=fixedStatusFixture()
        val recipient=assertNotNull(a.runtime.quickStatusState().recipient)
        val count=b.gatt.commands.size
        assertFalse(b.runtime.submitQuickStatus(recipient,CompanionQuickStatus.OK))
        assertFalse(b.runtime.submitQuickStatus(V1QuickStatusRecipient(),CompanionQuickStatus.OK))
        assertEquals(count,b.gatt.commands.size)
        b.wireAdapter.invalidate(BlePacketAuthorityAdapter.Invalidation.REVOCATION)
        val own=assertNotNull(b.runtime.quickStatusState().recipient)
        assertFalse(b.runtime.submitQuickStatus(own,CompanionQuickStatus.OK));assertEquals(count,b.gatt.commands.size)
        a.now=30100
        val ac=a.gatt.commands.size
        assertFalse(a.runtime.submitQuickStatus(recipient,CompanionQuickStatus.OK));assertEquals(ac,a.gatt.commands.size)
        a.runtime.disconnect();assertNull(a.runtime.quickStatusState().recipient)
        assertFalse(a.runtime.submitQuickStatus(recipient,CompanionQuickStatus.OK))
        a.runtime.close();b.runtime.close()
    }
    @Test fun fixedComposerHasNoLegacyFallbackAndRefusedWireCannotAdmit() {
        val old=ConfigurationFixture();old.name();old.clock()
        val count=old.gatt.commands.size
        assertFalse(old.runtime.submitQuickStatus(V1QuickStatusRecipient(),CompanionQuickStatus.OK))
        assertEquals(count,old.gatt.commands.size);assertNull(old.runtime.quickStatusState().recipient);old.runtime.close()
        for (fault in 0..3) {
            val f=ConfigurationFixture(profile=6,packetOptIn=true,wireAuthority=true,wireResponse={ bytes ->
                when(fault) { 0 -> bytes.copyOf(135);1 -> bytes+0.toByte();2 -> bytes.copyOf().also { it[120]=5 };else -> bytes.copyOf().also { it[60]=0 } }
            })
            assertNull(f.runtime.quickStatusState().recipient)
            val n=f.gatt.commands.size
            assertFalse(f.runtime.submitQuickStatus(V1QuickStatusRecipient(),CompanionQuickStatus.OK));assertEquals(n,f.gatt.commands.size)
            f.runtime.close()
        }
    }
    @Test fun fixedReceiveRefusesLengthVersionStatusNonceGenerationAndRevokedProof() {
        val f=fixedStatusFixture()
        val codec=io.github.nbjelanovic.otprotocol.CompanionRadioEventCodec
        val valid=checkNotNull(codec.encodeRecord(io.github.nbjelanovic.otprotocol.CompanionRadioEventRecord(17u,1u,
            io.github.nbjelanovic.otprotocol.CompanionRadioEvent(2,1,100u,3u,4,0)),allowProfile06=true))
        val faults=listOf(valid.copyOf(59),valid+0.toByte()) + listOf(5,8,24,27,36,46).map { offset -> valid.copyOf().also { it[offset]=0x7f } }
        for(bytes in faults) { f.gatt.emit(BleGattEvent.StreamIndication(bytes));assertNull(f.runtime.quickStatusState().received) }
        f.gatt.emit(BleGattEvent.StreamIndication(valid))
        assertEquals(CompanionQuickStatus.OK,f.runtime.quickStatusState().received)
        f.wireAdapter.invalidate(BlePacketAuthorityAdapter.Invalidation.MEMBERSHIP_CHANGE)
        f.packetEvent(2u,4,kind=2,generation=3u,detail=2)
        assertNull(f.runtime.quickStatusState().received);assertNull(f.runtime.quickStatusState().recipient)
        f.runtime.close()
    }
    @Test fun fixedStatusDeliveryNeverPromotesQueueOrTransmissionToPeerAck() {
        val f=fixedStatusFixture();val r=assertNotNull(f.runtime.quickStatusState().recipient)
        assertTrue(f.runtime.submitQuickStatus(r,CompanionQuickStatus.OK));val id=f.last().exchangeId
        f.packetEvent(1u,1,exchange=id,generation=3u)
        assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED,f.runtime.quickStatusState().outbound)
        f.packetEvent(2u,2,exchange=id,generation=3u)
        assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED,f.runtime.quickStatusState().outbound)
        f.packetEvent(3u,3,exchange=id,generation=3u)
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.quickStatusState().outbound)
        f.runtime.disconnect();assertEquals(V1QuickStatusState(),f.runtime.quickStatusState());f.runtime.close()
    }


    internal fun textCarrierHostFixture(): TextCarrierHostFixture {
        val f=ConfigurationFixture(profile=6,packetOptIn=true,wireAuthority=true,withSessionOwner=true).also { it.name();it.clock() }
        return TextCarrierHostFixture(checkNotNull(f.owner), { textWire(f) }, { textEmit(f,it) })
    }
    private fun textWire(f: ConfigurationFixture): CompanionTextSend {
        val wire = f.gatt.commands.last()
        val normalized = if (wire.copyOfRange(20, 24).decodeToString() == "OTQS") {
            wire.copyOf().also { "OTXC".encodeToByteArray().copyInto(it, 20) }
        } else wire
        return checkNotNull(CompanionTextCarrierCodec.decode(normalized, true)) as CompanionTextSend
    }

    private fun textEmit(f: ConfigurationFixture, value: CompanionTextRecord, quickStatus: Boolean = false) {
        val u = checkNotNull(CompanionTextCarrierCodec.encode(value, true))
        if (quickStatus) "OTQS".encodeToByteArray().copyInto(u, 20)
        val event = BleGattEvent.StreamIndication(u)
        if(f.gatt.closed) f.gatt.emitStale(event) else f.gatt.emit(event)
    }
    private fun textResult(f: ConfigurationFixture, disposition: Int=1, reason: Int=0, known: Boolean=true) {
        val r=textWire(f)
        textEmit(f,io.github.nbjelanovic.otprotocol.CompanionTextResult(r.reference,r.exchange,r.operation,disposition,reason,
            if(known)100uL else 0uL,if(known)4097u else 0u,if(known)1uL else 0uL))
    }
    private fun textDelivery(f: ConfigurationFixture, event: UInt, phase: Int, reason: Int=if(phase<=3)0 else 12,
        counter: ULong=1uL, origin: UInt=textWire(f).exchange) {
        val r=textWire(f)
        textEmit(f,io.github.nbjelanovic.otprotocol.CompanionTextDelivery(r.reference,event,origin,r.operation,100uL,4097u,counter,phase,reason))
    }
    @Test fun textOutboxKeepsOfflineIntentThroughOwnerRecreationThenDrainsWithFreshAuthority() {
        val storage = MemoryTextOutboxStorage()
        fun openOwner() = ConfigurationFixture(
            profile = 6, withSessionOwner = true, outboxStorage = storage,
            benchTextRecord = f7BenchPinRecord(),
        )
        val first = openOwner()
        first.completeBenchAuthority()
        first.name()
        first.clock()
        val owner = checkNotNull(first.owner)
        first.scheduler.advanceBy(0)
        val draft = "Meet at the trailhead"
        first.gatt.emit(BleGattEvent.Disconnected)
        val recipient = assertNotNull(owner.state.textMessages.recipient)
        assertTrue(owner.submitText(recipient, draft))
        assertEquals(V1QueuedText(draft, "Waiting"), owner.state.textMessages.queued.single())
        assertTrue(textOutboxCommands(first).isEmpty())
        owner.close()

        val reopened = openOwner()
        assertIs<BleRuntimeState.Negotiating>(reopened.runtime.state)
        val newOwner = checkNotNull(reopened.owner)
        assertEquals(V1QueuedText(draft, "Waiting"), newOwner.state.textMessages.queued.single())
        reopened.scheduler.advanceBy(0)
        assertTrue(textOutboxCommands(reopened).isEmpty())
        reopened.completeBenchAuthority()
        reopened.name()
        reopened.clock()
        reopened.scheduler.advanceBy(0)
        val sent = textOutboxCommands(reopened).single()
        assertEquals(draft, sent.text)
        assertEquals(2u, sent.reference.authorityExchange)
        textResult(reopened)
        assertEquals("Waiting", newOwner.state.textMessages.queued.single().status)
        textDelivery(reopened, 1u, 2)
        assertEquals("Sent", newOwner.state.textMessages.queued.single().status)
        textDelivery(reopened, 2u, 3)
        assertEquals(V1QueuedText(draft, "Delivered to the device"), newOwner.state.textMessages.queued.single())
        assertEquals(1, textOutboxCommands(reopened).size)
        newOwner.close()
    }

    /** I-141: after a cold start the saved recipient takes a message before any session; the next session sends it once. */
    @Test fun textOutboxQueuedBeforeAnySessionInANewProcessSendsOnceAtTheNextSession() {
        val storage = MemoryTextOutboxStorage()
        fun openOwner() = ConfigurationFixture(
            profile = 6, withSessionOwner = true, outboxStorage = storage,
            benchTextRecord = f7BenchPinRecord(),
        )
        // An earlier app run learned the recipient from a live, authenticated session.
        val earlier = openOwner()
        earlier.completeBenchAuthority()
        earlier.name()
        earlier.clock()
        earlier.scheduler.advanceBy(0)
        checkNotNull(earlier.owner).close()

        val cold = openOwner()
        val owner = checkNotNull(cold.owner)
        assertIs<BleRuntimeState.Negotiating>(cold.runtime.state)
        val draft = "Late 8"
        assertTrue(owner.submitText(assertNotNull(owner.state.textMessages.recipient), draft))
        assertEquals(V1QueuedText(draft, "Waiting"), owner.state.textMessages.queued.single())
        cold.scheduler.advanceBy(0)
        assertTrue(textOutboxCommands(cold).isEmpty())

        cold.completeBenchAuthority()
        cold.name()
        cold.clock()
        cold.scheduler.advanceBy(0)
        assertEquals(draft, textOutboxCommands(cold).single().text)
        textResult(cold)
        textDelivery(cold, 1u, 2)
        textDelivery(cold, 2u, 3)
        assertEquals(V1QueuedText(draft, "Delivered to the device"), owner.state.textMessages.queued.single())
        cold.scheduler.advanceBy(60_000)
        assertEquals(1, textOutboxCommands(cold).size)
        owner.close()
    }

    /** I-148: a text received while connected is still shown after the link drops and after an app restart. */
    @Test fun receivedTextStaysInTheConversationAfterDisconnectAndRestart() {
        val storage = MemoryTextOutboxStorage()
        val first = textOutboxFixture(storage)
        val owner = checkNotNull(first.owner)
        first.scheduler.advanceBy(0)
        val late = CompanionTextReceived(CompanionTextReference(17u, 0x05060708u, 3uL), 1u, 4097u, 1uL, "Late 8")
        textEmit(first, late)
        assertEquals("Late 8", owner.state.textMessages.received)
        first.gatt.emit(BleGattEvent.Disconnected)
        first.now += 11_000
        first.scheduler.advanceBy(11_000)
        assertEquals("Late 8", owner.state.textMessages.received)
        owner.close()

        val reopened = textOutboxFixture(storage)
        val newOwner = checkNotNull(reopened.owner)
        reopened.scheduler.advanceBy(0)
        assertEquals("Late 8", newOwner.state.textMessages.received)
        val lateShown = V1ConversationText("Late 8", "Received", incoming = true)
        assertEquals(listOf(lateShown), newOwner.state.textMessages.history.shown())

        // The board delivers the same radio message again in the new session: it is shown once.
        textEmit(reopened, late)
        assertEquals(listOf(lateShown), newOwner.state.textMessages.history.shown())
        val reply = "On my way"
        assertTrue(newOwner.submitText(assertNotNull(newOwner.state.textMessages.recipient), reply))
        reopened.scheduler.advanceBy(0)
        textResult(reopened)
        textDelivery(reopened, 2u, 2)
        textDelivery(reopened, 3u, 3)
        textEmit(reopened, late.copy(exchange = 4u, messageId = 4098u, counter = 2uL, text = "Camp at 6"))
        val conversation = listOf(lateShown, V1ConversationText(reply, "Delivered to the device", incoming = false),
            V1ConversationText("Camp at 6", "Received", incoming = true))
        assertEquals(conversation, newOwner.state.textMessages.history.shown())
        reopened.gatt.emit(BleGattEvent.Disconnected)
        assertEquals(conversation, newOwner.state.textMessages.history.shown())
        assertEquals("Camp at 6", newOwner.state.textMessages.received)
        assertFalse("Camp at 6" in newOwner.state.textMessages.toString())
        newOwner.close()
    }

    @Test fun textOutboxDoesNotReplayAWriteInterruptedByDisconnect() {
        val storage = MemoryTextOutboxStorage()
        val first = textOutboxFixture(storage)
        val owner = checkNotNull(first.owner)
        first.scheduler.advanceBy(0)
        val draft = "Trying the north route"
        assertTrue(owner.submitText(assertNotNull(owner.state.textMessages.recipient), draft))
        first.scheduler.advanceBy(0)
        assertEquals(draft, textOutboxCommands(first).single().text)
        first.gatt.emit(BleGattEvent.Disconnected)
        assertEquals(V1QueuedText(draft, "Delivery unconfirmed"), owner.state.textMessages.queued.single())
        textDelivery(first, 1u, 3) // A stale indication from the released GATT link.
        owner.close()

        val reopened = textOutboxFixture(storage)
        val newOwner = checkNotNull(reopened.owner)
        reopened.scheduler.advanceBy(0)
        assertTrue(textOutboxCommands(reopened).isEmpty())
        assertEquals(V1QueuedText(draft, "Delivery unconfirmed"), newOwner.state.textMessages.queued.single())
        newOwner.close()
    }

    @Test fun textOutboxBacksOffAndStopsAfterThreeAuthoritativeBusyRefusals() {
        val storage = MemoryTextOutboxStorage()
        val f = textOutboxFixture(storage)
        val owner = checkNotNull(f.owner)
        f.scheduler.advanceBy(0)
        val draft = "Waiting here"
        assertTrue(owner.submitText(assertNotNull(owner.state.textMessages.recipient), draft))
        f.scheduler.advanceBy(0)
        assertEquals(draft, textOutboxCommands(f).single().text)
        textResult(f, disposition = 2, reason = 9, known = false)
        assertEquals("Waiting", owner.state.textMessages.queued.single().status)

        f.scheduler.advanceBy(4_999)
        assertEquals(1, textOutboxCommands(f).size)
        f.scheduler.advanceBy(1)
        assertEquals(2, textOutboxCommands(f).size)
        textResult(f, disposition = 2, reason = 9, known = false)

        f.scheduler.advanceBy(14_999)
        assertEquals(2, textOutboxCommands(f).size)
        f.scheduler.advanceBy(1)
        val requests = textOutboxCommands(f)
        assertEquals(List(3) { draft }, requests.map { it.text })
        assertEquals(3, requests.map { it.operation }.distinct().size)
        textResult(f, disposition = 2, reason = 9, known = false)
        assertEquals(V1QueuedText(draft, "Failed"), owner.state.textMessages.queued.single())
        f.scheduler.advanceBy(5_000)
        assertEquals(3, textOutboxCommands(f).size)
        owner.close()
    }

    /** Task 3: a received quick status joins the history with its time and order, and is heard once. */
    @Test fun receivedQuickStatusIsKeptInTheConversationAndHeardOnce() {
        val storage = MemoryTextOutboxStorage()
        val heard = mutableListOf<V1ReceivedTextEntry>()
        val before = System.currentTimeMillis()
        val f = textOutboxFixture(storage, heard::add)
        val owner = checkNotNull(f.owner)
        f.scheduler.advanceBy(0)
        textEmit(f, CompanionTextReceived(CompanionTextReference(17u, 0x05060708u, 3uL), 1u, 4097u, 1uL, "Late 8"))
        // The received text above took event 1 on the shared stream.
        f.packetEvent(2u, 4, kind = 2, generation = 3u, receipt = 101u, detail = CompanionQuickStatus.NEED_ASSISTANCE.wireValue)
        val history = owner.state.textMessages.history
        assertEquals(listOf("Late 8", "Need assistance"), history.map { it.text })
        assertEquals(listOf(null, CompanionQuickStatus.NEED_ASSISTANCE), history.map { it.quickStatus })
        assertTrue(history.all { it.incoming && it.atMillis >= before })
        assertTrue(history[0].id < history[1].id)
        assertEquals(listOf(0, CompanionQuickStatus.NEED_ASSISTANCE.wireValue), heard.map { it.status })
        owner.close()

        // After a restart the status is still there; nothing is heard again.
        val reopened = textOutboxFixture(storage, heard::add)
        val newOwner = checkNotNull(reopened.owner)
        reopened.scheduler.advanceBy(0)
        assertEquals(history, newOwner.state.textMessages.history)
        assertEquals(2, heard.size)
        newOwner.close()
    }

    private fun List<V1ConversationText>.shown() = map { V1ConversationText(it.text, it.status, it.incoming) }

    private fun textOutboxFixture(storage: V1TextOutboxStorage, onReceived: (V1ReceivedTextEntry) -> Unit = {}) =
        ConfigurationFixture(
        profile = 6, packetOptIn = true, wireAuthority = true, withSessionOwner = true,
        outboxStorage = storage, onReceived = onReceived,
    ).also {
        it.name()
        it.clock()
    }

    private fun textOutboxCommands(fixture: ConfigurationFixture) = fixture.gatt.commands.mapNotNull {
        CompanionTextCarrierCodec.decode(it, allowProfile06 = true) as? CompanionTextSend
    }

    private class MemoryTextOutboxStorage : V1TextOutboxStorage {
        private var snapshot = V1TextOutboxSnapshot()
        var loads = 0
            private set
        var saves = 0
            private set

        override fun load(): V1TextOutboxSnapshot {
            loads++
            return snapshot
        }

        override fun save(snapshot: V1TextOutboxSnapshot): Boolean {
            saves++
            this.snapshot = snapshot
            return true
        }
    }


    @Test fun textComposerUsesActualCompletedOtyBindingAndByteBoundaries() {
        // D-309 (I-030): 86 bytes, what one radio frame carries.
        for(n in 85..87) for(text in listOf("x".repeat(n),"界".repeat(n/3)+"x".repeat(n%3),"🚲".repeat(n/4)+"x".repeat(n%4))) {
            val f=fixedStatusFixture();val recipient=assertNotNull(f.runtime.textState().recipient);val before=f.gatt.commands.size
            assertEquals(n<=86,f.runtime.submitText(recipient,text))
            assertEquals(before+if(n<=86)1 else 0,f.gatt.commands.size)
            if(n<=86) {
                val r=textWire(f);assertEquals(text,r.text);assertEquals(2u,r.epoch)
                assertEquals(17u,r.reference.nonce);assertEquals(0x05060708u,r.reference.authorityExchange)
                assertEquals(3uL,r.reference.generation);assertEquals(1uL,r.operation)
                assertTrue(r.exchange > r.reference.authorityExchange)
                assertEquals(58+n,f.gatt.commands.last().size)
                assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.textState().outbound)
            }
            f.runtime.close()
        }
    }
    @Test fun textRejectsBooleanOnlyAuthorityInvalidTextAndForeignOrStaleHandle() {
        val old=packetFixture();val oldHandle=assertNotNull(old.runtime.quickStatusState().recipient);val before=old.gatt.commands.size
        assertNull(old.runtime.textState().recipient);assertFalse(old.runtime.submitText(oldHandle,"test"));assertEquals(before,old.gatt.commands.size);old.runtime.close()
        val f=fixedStatusFixture();val other=fixedStatusFixture();val r=assertNotNull(f.runtime.textState().recipient);val n=f.gatt.commands.size
        for(text in listOf("","\uD800","x".repeat(91))) assertFalse(f.runtime.submitText(r,text))
        assertFalse(f.runtime.submitText(assertNotNull(other.runtime.textState().recipient),"test"))
        assertFalse(f.runtime.submitText(V1QuickStatusRecipient(),"test"));assertEquals(n,f.gatt.commands.size)
        f.runtime.disconnect();assertFalse(f.runtime.submitText(r,"test"));assertEquals(n,f.gatt.commands.size)
        f.runtime.close();other.runtime.close()
    }
    @Test fun textAllSevenAuthorityInvalidationsRefuseWithoutAWrite() {
        for(reason in listOf(BlePacketAuthorityAdapter.Invalidation.DISCONNECT,BlePacketAuthorityAdapter.Invalidation.LEASE_CHANGE,
            BlePacketAuthorityAdapter.Invalidation.OWNER_REPLACEMENT,BlePacketAuthorityAdapter.Invalidation.RESTART_AMBIGUITY,
            BlePacketAuthorityAdapter.Invalidation.REKEY,BlePacketAuthorityAdapter.Invalidation.MEMBERSHIP_CHANGE,BlePacketAuthorityAdapter.Invalidation.REVOCATION)) {
            val f=fixedStatusFixture();val r=assertNotNull(f.runtime.textState().recipient);val n=f.gatt.commands.size
            f.wireAdapter.invalidate(reason);assertFalse(f.runtime.submitText(r,"test"));assertEquals(n,f.gatt.commands.size)
            assertNull(f.runtime.textState().recipient);assertNull(f.runtime.textState().received);f.runtime.close()
        }
    }
    @Test fun textReceiveRejectsMalformedStaleReplayAndWrongAuthorityReference() {
        val f=fixedStatusFixture();val ref=io.github.nbjelanovic.otprotocol.CompanionTextReference(17u,0x05060708u,3uL)
        val good=io.github.nbjelanovic.otprotocol.CompanionTextReceived(ref,1u,4097u,1uL,"live text")
        val wire=checkNotNull(io.github.nbjelanovic.otprotocol.CompanionTextCarrierCodec.encode(good,true))
        for(bad in listOf(wire.copyOf(wire.size-1),wire+0.toByte())+listOf(5,8,24,25,26,30,54).map { offset->wire.copyOf().also{it[offset]=0x7f} }) {
            f.gatt.emit(BleGattEvent.StreamIndication(bad));assertNull(f.runtime.textState().received)
        }
        textEmit(f,good);assertEquals("live text",f.runtime.textState().received)
        textEmit(f,good.copy(text="duplicate"));assertEquals("live text",f.runtime.textState().received)
        textEmit(f,good.copy(exchange=2u,text="replayed counter"));assertEquals("live text",f.runtime.textState().received)
        textEmit(f,good.copy(exchange=2u,counter=2uL,text="next"));assertEquals("next",f.runtime.textState().received)
        f.wireAdapter.invalidate(BlePacketAuthorityAdapter.Invalidation.REVOCATION)
        textEmit(f,good.copy(exchange=3u,counter=3uL,text="revoked"));assertNull(f.runtime.textState().received);f.runtime.close()
    }
    @Test fun textAndOteUseOneCursorAndGapRetiresTheAttachment() {
        val f=fixedStatusFixture();val ref=io.github.nbjelanovic.otprotocol.CompanionTextReference(17u,0x05060708u,3uL)
        textEmit(f,io.github.nbjelanovic.otprotocol.CompanionTextReceived(ref,1u,4097u,1uL,"one"))
        f.packetEvent(2u,4,kind=2,generation=3u,detail=2)
        assertEquals(CompanionQuickStatus.NEED_ASSISTANCE,f.runtime.quickStatusState().received)
        textEmit(f,io.github.nbjelanovic.otprotocol.CompanionTextReceived(ref,3u,4098u,2uL,"three"))
        f.packetEvent(2u,4,kind=2,generation=3u,detail=1,receipt=101uL)
        assertEquals("three",f.runtime.textState().received)
        textEmit(f,io.github.nbjelanovic.otprotocol.CompanionTextReceived(ref,5u,4099u,3uL,"gap"))
        assertNull(f.runtime.textState().recipient);assertNull(f.runtime.textState().received);assertTrue(f.gatt.closed);f.runtime.close()
    }
    @Test fun textQueueTxAndMatchingDeliveryEvidenceAreDistinctInBothResultRaces() {
        for(resultFirst in listOf(true,false)) {
            val f=fixedStatusFixture();assertTrue(f.runtime.submitText(assertNotNull(f.runtime.textState().recipient),"test"))
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,f.runtime.textState().outbound)
            if(resultFirst)textResult(f)
            textDelivery(f,1u,1);if(!resultFirst)textResult(f)
            assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED,f.runtime.textState().outbound)
            textDelivery(f,2u,2);assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED,f.runtime.textState().outbound)
            textDelivery(f,3u,3);assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.textState().outbound)
            f.runtime.disconnect();assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.textState().outbound)
            assertFalse(f.runtime.textState().currentAttachment);f.runtime.close()
        }
    }
    @Test fun textWrongPendingIdentityCannotPromoteDeliveryAndLateAckCannotRecoverUnknown() {
        val f=fixedStatusFixture();f.runtime.submitText(assertNotNull(f.runtime.textState().recipient),"test")
        textResult(f);textDelivery(f,1u,2)
        textDelivery(f,2u,3,origin=textWire(f).exchange+1u)
        assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED,f.runtime.textState().outbound)
        textDelivery(f,2u,3,counter=2uL)
        assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,f.runtime.textState().outbound);assertTrue(f.gatt.closed)
        textDelivery(f,2u,3);assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,f.runtime.textState().outbound);f.runtime.close()
    }
    @Test fun textRefusedUnknownFailedTimeoutAndDisconnectAreTerminalWithoutResend() {
        for(end in 0..4) {
            val f=fixedStatusFixture();f.runtime.submitText(assertNotNull(f.runtime.textState().recipient),"test");val count=f.gatt.commands.size
            when(end) {0->textResult(f,2,4,false);1->textResult(f,3,12,false);2->textDelivery(f,1u,5,11)
                3->f.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS);else->f.runtime.disconnect()}
            val expected=when(end){0->BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION;2->BlePacketDeliveryPhase.FAILED;else->BlePacketDeliveryPhase.OUTCOME_UNKNOWN}
            assertEquals(expected,f.runtime.textState().outbound)
            textDelivery(f,2u,3);assertEquals(expected,f.runtime.textState().outbound);assertEquals(count,f.gatt.commands.size);f.runtime.close()
        }
    }
    @Test fun textSynchronousAckBeforeFalsePlatformReturnRemainsHistoricalEvidence() {
        val f=fixedStatusFixture();f.gatt.writeResult=false
        f.gatt.onCommand={textDelivery(f,1u,1);textDelivery(f,2u,2);textDelivery(f,3u,3)}
        assertFalse(f.runtime.submitText(assertNotNull(f.runtime.textState().recipient),"test"))
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK,f.runtime.textState().outbound)
        assertFalse(f.runtime.textState().currentAttachment);assertTrue(f.gatt.closed);f.runtime.close()
    }
    @Test fun textExpiryRevokesIdleProjectionAndOperationExhaustionNeverWraps() {
        val f=fixedStatusFixture();val r=assertNotNull(f.runtime.textState().recipient);val n=f.gatt.commands.size
        f.now=30100;f.scheduler.advanceBy(30000)
        assertNull(f.runtime.textState().recipient);assertFalse(f.runtime.submitText(r,"test"));assertEquals(n,f.gatt.commands.size);assertTrue(f.gatt.closed);f.runtime.close()
        val g=fixedStatusFixture();val own=assertNotNull(g.runtime.textState().recipient);val before=g.gatt.commands.size
        g.runtime.javaClass.getDeclaredField("textOperation").also{it.isAccessible=true}.setLong(g.runtime,-1L)
        assertFalse(g.runtime.submitText(own,"test"));assertEquals(before,g.gatt.commands.size);assertTrue(g.gatt.closed);g.runtime.close()
        val h=fixedStatusFixture();val handle=assertNotNull(h.runtime.textState().recipient)
        h.runtime.javaClass.getDeclaredField("nextRequestId").also{it.isAccessible=true}.setLong(h.runtime,0xffff_ffffL)
        assertTrue(h.runtime.submitText(handle,"last exchange"));assertEquals(UInt.MAX_VALUE,textWire(h).exchange)
        textResult(h,2,9,false);val writes=h.gatt.commands.size
        assertFalse(h.runtime.submitText(handle,"no wrap"));assertEquals(writes,h.gatt.commands.size);assertTrue(h.gatt.closed);h.runtime.close()
    }

    @Test fun f7BenchSendsProtectedAuthorityQueryBeforeSnapshotAndProjectsTextOnce() {
        val sender = ConfigurationFixture(profile = 6, benchTextRecord = f7BenchPinRecord(), withSessionOwner = true)
        val receiver = ConfigurationFixture(profile = 6, benchTextRecord = f7BenchPinRecord(swapIds = true), withSessionOwner = true)
        for (fixture in listOf(sender, receiver)) {
            assertIs<BleRuntimeState.Negotiating>(fixture.runtime.state)
            assertNull(fixture.runtime.textState().recipient)
            val request = checkNotNull(CompanionAuthorityCodec.decodeRequest(fixture.gatt.commands.last()))
            assertEquals(2u, request.exchange)
            assertEquals(17u, request.nonce)
            assertEquals(1uL, request.group)
            assertEquals(2u, request.epoch)
            val pinnedPeer = if (fixture === sender) 33 else 1
            assertContentEquals(ByteArray(32) { (it + pinnedPeer).toByte() }, request.remoteIdentity)
            fixture.completeBenchAuthority { response ->
                if (fixture === receiver) {
                    val local = response.copyOfRange(28, 60)
                    response.copyOfRange(60, 92).copyInto(response, 28)
                    local.copyInto(response, 60)
                }
            }
            assertIs<BleRuntimeState.Ready>(fixture.runtime.state)
            fixture.name()
            fixture.clock()
        }

        val text = "Café 界, keep this private"
        val senderOwner = checkNotNull(sender.owner)
        val receiverOwner = checkNotNull(receiver.owner)
        val log = mutableListOf<String>()
        val transitions = MeshTrailLogTransitions { _, value -> log += value }
        val messages = mutableListOf<String>()
        checkNotNull(receiverOwner.observe { state ->
            transitions.observeService(state)
            state.textMessages.received?.let(messages::add)
        }).use {
            val handle = checkNotNull(sender.runtime.textState().recipient)
            val before = sender.gatt.commands.size
            assertFalse(senderOwner.submitText(handle, "界".repeat(31)))
            assertEquals(before, sender.gatt.commands.size)
            assertTrue(senderOwner.submitText(handle, text))
            val sent = textWire(sender)
            assertEquals(text, sent.text)
            assertEquals(2u, sent.reference.authorityExchange)
            assertTrue(sent.exchange > 3u)
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE, sender.runtime.textState().outbound)
            textResult(sender)
            assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED, sender.runtime.textState().outbound)
            textDelivery(sender, 1u, 2)
            assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED, sender.runtime.textState().outbound)
            sender.now += ACTION_RESULT_TIMEOUT_MILLIS
            sender.scheduler.advanceBy(ACTION_RESULT_TIMEOUT_MILLIS)
            assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED, sender.runtime.textState().outbound)

            val received = CompanionTextReceived(CompanionTextReference(17u, 2u, 3uL), 1u, 4097u, 1uL, sent.text)
            textEmit(receiver, received.copy(text = "1"), quickStatus = true)
            assertNull(receiver.runtime.textState().received)
            textEmit(receiver, received)
            textEmit(receiver, received)
            textDelivery(sender, 2u, 3)
            assertEquals(listOf(text), messages)
            assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK, sender.runtime.textState().outbound)
            assertTrue(log.none { text in it })
            assertFalse(text in receiver.runtime.textState().toString())
        }
        senderOwner.close()
        receiverOwner.close()
    }

    @Test fun f6BenchProjectsAllProtectedStatusesAndCorrelatesBoardAck() {
        for (status in CompanionQuickStatus.entries) {
            val storage = MemoryTextOutboxStorage()
            val fixture = ConfigurationFixture(
                profile = 6,
                benchTextRecord = f6BenchPinRecord(),
                withSessionOwner = true,
                outboxStorage = storage,
            )
            val runtime = fixture.runtime
            val owner = checkNotNull(fixture.owner)
            assertIs<BleRuntimeState.Negotiating>(runtime.state)
            assertNull(runtime.quickStatusState().recipient)
            assertEquals("OTQY", fixture.gatt.commands.last().copyOfRange(20, 24).decodeToString())
            fixture.completeBenchAuthority(quickStatus = true)
            assertIs<BleRuntimeState.Ready>(runtime.state)
            fixture.name()
            fixture.clock()

            val recipient = assertNotNull(runtime.quickStatusState().recipient)
            val before = fixture.gatt.commands.size
            assertNull(runtime.textState().recipient)
            assertFalse(owner.submitText(recipient, "1"))
            assertFalse(owner.submitQuickStatus(V1QuickStatusRecipient(), status))
            assertEquals(before, fixture.gatt.commands.size)
            assertTrue(owner.submitQuickStatus(recipient, status))
            val sent = textWire(fixture)
            assertEquals("OTQS", fixture.gatt.commands.last().copyOfRange(20, 24).decodeToString())
            assertEquals(status.wireValue.toString(), sent.text)
            assertEquals(2u, sent.reference.authorityExchange)
            assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE, runtime.quickStatusState().outbound)
            textResult(fixture)
            assertEquals(BlePacketDeliveryPhase.QUEUE_ACCEPTED, runtime.quickStatusState().outbound)

            val received = CompanionTextReceived(sent.reference, 1u, 4098u, 1uL, sent.text)
            textEmit(fixture, received)
            textEmit(fixture, received.copy(text = "0"), quickStatus = true)
            textEmit(fixture, received.copy(text = "12"), quickStatus = true)
            assertNull(runtime.quickStatusState().received)
            textEmit(fixture, received, quickStatus = true)
            assertEquals(status, runtime.quickStatusState().received)
            val other = CompanionQuickStatus.entries.first { it != status }
            textEmit(fixture, received.copy(text = other.wireValue.toString()), quickStatus = true)
            assertEquals(status, runtime.quickStatusState().received)
            // I-257: the received status is saved as that status (its label), never as the wire digit.
            val incoming = runtime.textState().history.single { it.incoming }
            assertEquals(V1QuickStatusComposer.label(status), incoming.text)
            assertEquals(status, incoming.quickStatus)
            assertNull(runtime.textState().recipient)
            textDelivery(fixture, 2u, 2)
            assertEquals(BlePacketDeliveryPhase.TRANSMISSION_COMPLETED, runtime.quickStatusState().outbound)
            textDelivery(fixture, 3u, 3)
            assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK, runtime.quickStatusState().outbound)
            fixture.scheduler.advanceBy(0)
            // I-257: the sent status stays in the history with the board's answer. Nothing is queued or resent.
            assertEquals(listOf(V1QueuedText(V1QuickStatusComposer.label(status), "Delivered to the device")),
                runtime.textState().queued)
            val sends = textSends(fixture)
            fixture.scheduler.advanceBy(60_000)
            assertEquals(sends, textSends(fixture))
            owner.close()
            assertEquals(1, storage.loads)
        }
    }

    /**
     * I-257 (bench 2026-12-09, F6 S2): the trial admits one status each way per board arm, so a second
     * status in the same arm is refused (disposition 2, reason 12). That refusal must not hide the first
     * status the other device received, and both phones keep the conversation after the arm ends and the
     * link drops, so the Paired device entry and a received Need assistance stay.
     */
    @Test fun f6BenchKeepsStatusesAfterTheLinkDropsAndARefusalDoesNotHideADeliveredOne() {
        val storage = MemoryTextOutboxStorage()
        val heard = mutableListOf<V1ReceivedTextEntry>()
        val fixture = ConfigurationFixture(profile = 6, benchTextRecord = f6BenchPinRecord(), withSessionOwner = true,
            outboxStorage = storage, onReceived = { heard += it })
        val runtime = fixture.runtime
        val owner = checkNotNull(fixture.owner)
        fixture.completeBenchAuthority(quickStatus = true)
        fixture.name()
        fixture.clock()
        val recipient = assertNotNull(runtime.quickStatusState().recipient)

        assertTrue(owner.submitQuickStatus(recipient, CompanionQuickStatus.OK))
        val first = textWire(fixture)
        assertEquals(listOf(V1QueuedText("I'm OK", "Waiting")), runtime.textState().queued)
        textResult(fixture)
        textDelivery(fixture, 1u, 2)
        assertEquals(listOf(V1QueuedText("I'm OK", "Sent")), runtime.textState().queued)
        textDelivery(fixture, 2u, 3)
        assertEquals(BlePacketDeliveryPhase.PROTECTED_PEER_ACK, runtime.quickStatusState().outbound)
        textEmit(fixture, CompanionTextReceived(first.reference, 3u, 4098u, 1uL, "2"), quickStatus = true)
        assertEquals(listOf("Need assistance"), heard.map { it.text })

        // The second status in the same arm: the board answers "rejected" without sending it.
        assertTrue(owner.submitQuickStatus(recipient, CompanionQuickStatus.ANYONE_ONLINE))
        textResult(fixture, disposition = 2, reason = 12, known = false)
        assertEquals(BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION, runtime.quickStatusState().outbound)
        val expected = listOf(
            V1QueuedText("I'm OK", "Delivered to the device"),
            V1QueuedText("Anyone online?", "Failed"),
        )
        assertEquals(expected, runtime.textState().queued)

        // The arm ends and the link drops: both directions stay in the conversation.
        runtime.disconnect()
        assertEquals(V1QuickStatusState(), runtime.quickStatusState())
        val after = runtime.textState()
        assertNull(after.recipient)
        assertEquals(expected, after.queued)
        assertEquals(listOf("I'm OK", "Need assistance", "Anyone online?"), after.history.map { it.text })
        assertEquals(CompanionQuickStatus.NEED_ASSISTANCE, after.history.single { it.incoming }.quickStatus)
        assertTrue(V1ConversationRules.pendingAssistance(after.history, 0L) != null)
        owner.close()

        // A new owner (app reopened) still lists them; a refused status is not queued for a resend.
        val reopened = ConfigurationFixture(profile = 6, benchTextRecord = f6BenchPinRecord(), withSessionOwner = true,
            outboxStorage = storage)
        assertEquals(listOf("I'm OK", "Need assistance", "Anyone online?"),
            reopened.runtime.textState().history.map { it.text })
        reopened.completeBenchAuthority(quickStatus = true)
        reopened.scheduler.advanceBy(60_000)
        assertEquals(0, textSends(reopened))
        checkNotNull(reopened.owner).close()
    }

    /** Phone-trial send records (kind 0x0a, OTQS or OTXC) the phone wrote to the board. */
    private fun textSends(f: ConfigurationFixture) = f.gatt.commands.count {
        it.size > 23 && it[6] == 0x0a.toByte() && it[20] == 'O'.code.toByte() && it[21] == 'T'.code.toByte() &&
            (it.copyOfRange(22, 24).decodeToString() in setOf("QS", "XC"))
    }

    /**
     * I-257: a status the phone could not send leaves no entry; one whose write may have reached the board
     * is kept as "Delivery unconfirmed", never queued or sent again by itself.
     */
    @Test fun f6BenchUnsentStatusLeavesNoEntryAndAFailedWriteIsUnconfirmed() {
        val storage = MemoryTextOutboxStorage()
        val fixture = ConfigurationFixture(profile = 6, benchTextRecord = f6BenchPinRecord(), withSessionOwner = true,
            outboxStorage = storage)
        fixture.completeBenchAuthority(quickStatus = true)
        fixture.name()
        fixture.clock()
        val owner = checkNotNull(fixture.owner)
        val recipient = assertNotNull(fixture.runtime.quickStatusState().recipient)
        assertFalse(owner.submitQuickStatus(V1QuickStatusRecipient(), CompanionQuickStatus.OK))
        assertTrue(fixture.runtime.textState().queued.isEmpty())
        fixture.gatt.writeResult = false
        assertFalse(owner.submitQuickStatus(recipient, CompanionQuickStatus.OK))
        assertEquals(listOf(V1QueuedText("I'm OK", "Delivery unconfirmed")), fixture.runtime.textState().queued)
        val sent = textSends(fixture)
        fixture.scheduler.advanceBy(60_000)
        assertEquals(sent, textSends(fixture))
        owner.close()
    }

    @Test fun f6AndF7ProofModesCannotSubstituteForOneAnother() {
        val statuses = ConfigurationFixture(profile = 6, benchTextRecord = f6BenchPinRecord())
        statuses.completeBenchAuthority(quickStatus = true) {
            "OTY0".encodeToByteArray().copyInto(it, 20)
        }
        assertIs<BleRuntimeState.Failed>(statuses.runtime.state)
        assertNull(statuses.runtime.quickStatusState().recipient)
        statuses.runtime.close()

        val text = ConfigurationFixture(profile = 6, benchTextRecord = f7BenchPinRecord())
        text.completeBenchAuthority { "OTQY".encodeToByteArray().copyInto(it, 20) }
        assertIs<BleRuntimeState.Failed>(text.runtime.state)
        assertNull(text.runtime.textState().recipient)
        text.runtime.close()
    }

    private fun f6BenchPinRecord(): ByteArray =
        f7BenchPinRecord().decodeToString().replace("meshtrail-f7-bench-v1", "meshtrail-f6-bench-v1").encodeToByteArray()

    @Test fun f7BenchRejectsMismatchedLocalPinAndKeepsProfileFive() {
        val mismatched = ConfigurationFixture(profile = 6, benchTextRecord = f7BenchPinRecord())
        assertNotNull(CompanionAuthorityCodec.decodeRequest(mismatched.gatt.commands.last()))
        val before = mismatched.gatt.commands.size
        mismatched.completeBenchAuthority { it[28] = (it[28] + 1).toByte() }
        assertIs<BleRuntimeState.Failed>(mismatched.runtime.state)
        assertNull(mismatched.runtime.textState().recipient)
        assertEquals(before, mismatched.gatt.commands.size)
        mismatched.runtime.close()

        for (record in listOf(null, "incorrect record".encodeToByteArray(), f7BenchPinRecord())) {
            val legacy = ConfigurationFixture(profile = 5, benchTextRecord = record)
            assertIs<BleRuntimeState.Ready>(legacy.runtime.state)
            assertTrue(legacy.gatt.commands.none { CompanionAuthorityCodec.decodeRequest(it) != null })
            assertNull(legacy.runtime.textState().recipient)
            legacy.runtime.close()
        }
        val invalid = ConfigurationFixture(profile = 6, benchTextRecord = "incorrect record".encodeToByteArray())
        assertIs<BleRuntimeState.Failed>(invalid.runtime.state)
        assertTrue(invalid.gatt.commands.none { CompanionAuthorityCodec.decodeRequest(it) != null })
        invalid.runtime.close()
    }

    @Test fun f7BenchRecordIsExactAndRejectsInvalidOrPartialPins() {
        val record = f7BenchPinRecord()
        val pins = assertNotNull(F7BenchPins.decode(record))
        assertFalse(pins.toString().contains("01020304"))
        val raw = record.decodeToString()
        val localLine = raw.lineSequence().first { it.startsWith("local=") }.substringAfter('=')
        val peerLine = raw.lineSequence().first { it.startsWith("peer=") }.substringAfter('=')
        for (bad in listOf(raw.trimEnd(), raw + "\n", raw.replace("\n", "\r\n"),
            raw.replace(localLine, localLine.uppercase()), raw.replace(localLine, "0".repeat(64)),
            raw.replace(peerLine, localLine), raw.replace("0000000000000001", "0000000000000000"),
            raw.replace("epoch=00000002", "epoch=00000000"),
            raw.replace("revision=0000000000000004", "revision=0000000000000000"))) {
            assertNull(F7BenchPins.decode(bad.encodeToByteArray()))
        }
    }

    private fun f7BenchPinRecord(swapIds: Boolean = false): ByteArray {
        fun hex(first: Int) = (first until first + 32).joinToString("") { it.toString(16).padStart(2, '0') }
        val local = hex(if (swapIds) 33 else 1)
        val peer = hex(if (swapIds) 1 else 33)
        return ("meshtrail-f7-bench-v1\nlocal=$local\npeer=$peer\n" +
            "group=0000000000000001\nepoch=00000002\nrevision=0000000000000004\n").encodeToByteArray()
    }

    @Test
    fun protectedProfileFiveGroupRosterBindsTheCurrentOwnerAndRejectsRetiredFrames() {
        val wire = GroupRosterResponseFixture
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        assertTrue(owner.state.groupRoster.supported)
        assertFalse(owner.submitBoardGroupAction(V1BoardGroupAction.Create(locationRule = 1)))
        assertTrue(owner.submitBoardGroupAction(V1BoardGroupAction.Refresh))
        val discover = f.last()
        assertEquals(0x0b, discover.kind)
        assertEquals(f.nonce, discover.sessionNonce)
        assertContentEquals(wire.message(wire.DISCOVER), discover.payload)

        val previousNonce = CompanionConfigurationFrame(
            0x8f, f.nonce - 1u, discover.exchangeId, wire.message(wire.DISCOVER), f.profile,
        )
        f.gatt.emit(BleGattEvent.StreamIndication(assertNotNull(f.codec.encodeFrame(previousNonce))))
        assertEquals(discover.exchangeId, f.last().exchangeId)
        assertTrue(owner.state.groupRoster.busy)

        f.respond(0x8f, wire.message(wire.DISCOVER))
        for (offset in wire.rosterBytes().indices step 42) {
            assertContentEquals(wire.readRequest(0, offset), f.last().payload)
            f.respond(0x8f, wire.rosterResult(0, offset))
        }
        for (slot in 1..3) {
            assertContentEquals(wire.readRequest(slot), f.last().payload)
            f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        }
        val group = owner.state.groupRoster.groups.single()
        assertEquals(wire.GROUP_ID, group.groupId)
        assertTrue(owner.submitBoardGroupAction(V1BoardGroupAction.StopTrust(group)))
        assertContentEquals(wire.message(wire.STOP_TRUST) + wire.scope(), f.last().payload)

        val stop = f.last().exchangeId
        val writes = f.gatt.commands.size
        f.gatt.emit(BleGattEvent.Disconnected)
        f.respond(0x8f, wire.message(wire.STOP_TRUST) + wire.scope(), stop, stale = true)
        assertTrue(owner.state.groupRoster.groups.isEmpty())
        assertFalse(owner.submitBoardGroupAction(V1BoardGroupAction.StopTrust(group)))
        assertEquals(writes, f.gatt.commands.size)
        owner.close()
    }

    @Test
    fun aGroupActionTappedWhileAJoinProgressReadIsOutGoesOnceTheReadIsAnswered() {
        // I-202, 2026-12-02 bench: a tap landed while the Group tab's 2-second Join Progress read was out and was
        // refused with "The group request could not start"; nothing reached the board.
        val wire = GroupRosterResponseFixture
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        assertTrue(owner.submitBoardGroupAction(V1BoardGroupAction.JoinProgress))
        val read = f.last()
        assertContentEquals(wire.message(8), read.payload)
        val writes = f.gatt.commands.size
        assertTrue(owner.submitBoardGroupAction(V1BoardGroupAction.Refresh), "kept, not refused")
        assertEquals(writes, f.gatt.commands.size, "nothing more is written while the read is out")
        assertTrue(owner.state.groupRoster.busy)
        f.respond(0x8f, wire.message(8) + ByteArray(12))
        assertContentEquals(wire.message(wire.DISCOVER), f.last().payload, "the tapped action goes at once")
        assertEquals(1, f.gatt.commands.mapNotNull { groupFrameCodec.decodeFrame(it, 5) }
            .count { it.kind == 0x0b && it.payload.getOrNull(5) == wire.DISCOVER.toByte() }, "sent once")
        owner.close()
    }

    @Test
    fun groupChatReadsTheGroupsAfterConnectingThenAsksForTextsAndSendsOnce() {
        val wire = GroupRosterResponseFixture
        val received = mutableListOf<V1GroupChatMessage>()
        // I-595: the store tells the turns apart by the same clock as the timers.
        var clock = { 0L }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = { received += it },
            groupStore = V1GroupChatStore { 1_000_000L + clock() })
        clock = { f.scheduler.nowMillis }
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        // Task 5: the groups are read by themselves once after connecting.
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        assertContentEquals(wire.message(wire.DISCOVER), f.last().payload)
        f.respond(0x8f, wire.message(wire.DISCOVER))
        for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
        for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        assertEquals(wire.GROUP_ID, owner.state.groupRoster.groups.single().groupId)
        // Then the board is asked for texts every few seconds; it has no push.
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        assertEquals(11, f.last().payload[5].toInt())
        f.respond(0x8f, groupText(boot = 7, serial = 1, group = wire.GROUP_ID, text = "Hi"))
        // A first answer teaches the boot; the kept texts are read again from its start at once.
        assertEquals(11, f.last().payload[5].toInt())
        assertEquals(0, readAfter(f.last().payload))
        f.respond(0x8f, groupText(boot = 7, serial = 1, group = wire.GROUP_ID, text = "Hi"))
        assertEquals(1, readAfter(f.last().payload))
        f.respond(0x8f, byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0))
        // I-212: the group shares location, so every second poll also reads the members' positions.
        assertEquals(13, f.last().payload[5].toInt())
        f.respond(0x8f, byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 13, 5, 0))
        // I-551: and whether the group is still as shown.
        assertContentEquals(wire.readRequest(0), f.last().payload)
        f.respond(0x8f, wire.rosterResult(0, 0))
        // Texts the board kept before the app reached it are shown but not notified.
        assertTrue(received.isEmpty())
        assertEquals(listOf("Hi"), owner.state.groupChat.messages.map { it.text })
        assertEquals(true, owner.state.groupChat.available)
        // I-590: while a sent text waits for a member, each turn asks about it and then reads new texts at once.
        fun counts(operation: Int, number: Int, vararg tail: Byte) = java.nio.ByteBuffer.allocate(20 + tail.size)
            .order(java.nio.ByteOrder.LITTLE_ENDIAN).put(byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, operation.toByte(), 0, 0))
            .putLong(wire.GROUP_ID.toLong()).putInt(number).put(tail).array()
        assertTrue(owner.submitGroupText(wire.GROUP_ID, "On my way"))
        f.respond(0x8f, counts(10, 21, 2, 0))
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        assertEquals(12, f.last().payload[5].toInt())
        f.respond(0x8f, counts(12, 21, 2, 0, 1, 0))
        assertEquals(11, f.last().payload[5].toInt())
        f.respond(0x8f, byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0))
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        assertEquals(12, f.last().payload[5].toInt())
        f.respond(0x8f, counts(12, 21, 2, 0, 2, 0))
        assertEquals(11, f.last().payload[5].toInt())
        f.respond(0x8f, byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0))
        // The members' positions and the group check may follow in the same turn.
        repeat(4) {
            when (f.last().payload[5].toInt()) {
                13 -> f.respond(0x8f, byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 13, 5, 0))
                wire.READ_ROSTER -> f.respond(0x8f, wire.rosterAnswer(f.last().payload))
                else -> Unit
            }
        }
        // Sending goes out once; an unanswered send is never repeated by itself.
        assertTrue(owner.submitGroupText(wire.GROUP_ID, "Camp at 6"))
        assertEquals(10, f.last().payload[5].toInt())
        val sends = f.gatt.commands.count { groupFrameCodec.decodeFrame(it, 5)?.payload?.getOrNull(5) == 10.toByte() }
        f.scheduler.advanceBy(6_000)
        assertEquals(sends, f.gatt.commands.count { groupFrameCodec.decodeFrame(it, 5)?.payload?.getOrNull(5) == 10.toByte() })
        // D-481: it stays in the chat, and the person decides whether it goes again.
        assertEquals(listOf("On my way" to null, "Camp at 6" to V1GroupHold.UNCONFIRMED),
            owner.state.groupChat.messages.filter { !it.incoming }.map { it.text to it.hold })
        owner.close()
    }

    @Test fun aMemberGoneFromTheDevicesListIsToldInTheGroupChat() {
        // I-598: compared with the list an earlier run of the app kept.
        val wire = GroupRosterResponseFixture
        val names = object : V1GroupNameStore {
            var members = listOf(V1BoardGroupMember("Admin", true, "23".repeat(8)), V1BoardGroupMember("Paul", false, "44".repeat(8)))
            override fun name(groupId: ULong): String? = null
            override fun administrator(groupId: ULong) = false
            override fun save(groupId: ULong, name: String, administrator: Boolean) = false
            override fun members(groupId: ULong) = members
            override fun keepMembers(groupId: ULong, members: List<V1BoardGroupMember>) { this.members = members }
        }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, groupNames = names)
        f.name(); f.clock()
        var served: UInt? = null
        repeat(80) {
            f.scheduler.advanceBy(250)
            val frame = f.last()
            if (frame.kind != CompanionGroupConfigurationCodec.REQUEST_KIND || served == frame.exchangeId) return@repeat
            served = frame.exchangeId
            f.respond(0x8f, when (val op = frame.payload[5].toInt()) {
                wire.DISCOVER -> wire.message(op)
                wire.READ_ROSTER -> wire.rosterAnswer(frame.payload)
                else -> wire.message(op, wire.MISSING)
            })
        }
        val line = f.runtime.groupChatState().lines.single()
        assertEquals(listOf(wire.GROUP_ID, V1GroupLineKind.LEFT, "Paul"), listOf(line.groupId, line.kind, line.name))
        assertEquals(listOf("Admin"), names.members.map { it.alias })
        f.owner?.close()
    }

    @Test
    fun aGroupGoneFromTheDeviceLeavesAnOldChatWithItsOwnNameThatCanBeDeleted() {
        // I-583 (2026-12-28, Galaxy S24): after leaving, the chat took the invitation's label (the name of the
        // device that sent it), looked usable and could not be deleted.
        val wire = GroupRosterResponseFixture
        val names = object : V1GroupNameStore {
            var kept: String? = "Bench gateway"
            var members = emptyList<V1BoardGroupMember>()
            override fun name(groupId: ULong) = kept
            override fun administrator(groupId: ULong) = false
            override fun save(groupId: ULong, name: String, administrator: Boolean) = false
            override fun keepName(groupId: ULong, name: String) { kept = V1GroupNameRules.clean(name) ?: return }
            override fun members(groupId: ULong) = members
            override fun keepMembers(groupId: ULong, members: List<V1BoardGroupMember>) { this.members = members }
        }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, groupNames = names)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val roster = wire.namedRoster("Home")
        var held = true
        var served: UInt? = null
        fun runFor(millis: Long) = repeat((millis / 250).toInt()) {
            f.scheduler.advanceBy(250)
            val frame = f.last()
            if (frame.kind != CompanionGroupConfigurationCodec.REQUEST_KIND || served == frame.exchangeId) return@repeat
            served = frame.exchangeId
            val payload = frame.payload
            f.respond(0x8f, when (val op = payload[5].toInt()) {
                wire.DISCOVER -> wire.message(wire.DISCOVER)
                wire.READ_ROSTER -> if (payload[8].toInt() != 0 || !held) wire.message(wire.READ_ROSTER, wire.MISSING)
                    else wire.rosterResult(0, (payload[10].toInt() and 0xff) or (payload[11].toInt() and 0xff shl 8),
                        bytes = roster, scope = wire.scopeFor(roster))
                11 -> if (readAfter(payload) == 0) groupText(boot = 7, serial = 1, group = wire.GROUP_ID, text = "At the ford")
                    else byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 5, 0)
                else -> wire.message(op, wire.MISSING)
            })
        }
        runFor(20_000)
        val group = owner.state.groupRoster.groups.single()
        assertEquals("Home", V1GroupNameRules.shown(group, wire.GROUP_ID, names))
        assertTrue(owner.state.groupChat.left.isEmpty())
        assertFalse(owner.deleteGroupChat(wire.GROUP_ID), "a group in use keeps its chat")

        held = false
        runFor(30_000)
        assertTrue(owner.state.groupRoster.groups.isEmpty())
        assertEquals(mapOf(wire.GROUP_ID to V1GroupLeft.GONE), owner.state.groupChat.left)
        assertEquals("Home", V1GroupNameRules.shown(null, wire.GROUP_ID, names))
        assertTrue(names.members.isNotEmpty(), "an old chat still names its senders")

        assertTrue(owner.deleteGroupChat(wire.GROUP_ID))
        assertTrue(owner.state.groupChat.messages.isEmpty(), "gone at once")
        assertTrue(names.members.isEmpty())
        runFor(20_000)
        assertTrue(owner.state.groupChat.messages.isEmpty())
        owner.close()
    }

    @Test
    fun aGroupThatEndsOnTheBoardShowsAsEndedWithinSecondsAndNothingIsTapped() {
        // I-551 (2026-12-26 bench): the board knew; the open page showed the group as live until Refresh.
        val wire = GroupRosterResponseFixture
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {})
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val old = wire.rosterBytes()
        val ended = wire.endedRoster()
        var over = false
        var rosterReads = 0
        var served: UInt? = null
        fun runFor(millis: Long) = repeat((millis / 250).toInt()) {
            f.scheduler.advanceBy(250)
            val frame = f.last()
            if (frame.kind != CompanionGroupConfigurationCodec.REQUEST_KIND || served == frame.exchangeId) return@repeat
            served = frame.exchangeId
            val payload = frame.payload
            f.respond(0x8f, when (val op = payload[5].toInt()) {
                wire.DISCOVER -> wire.message(wire.DISCOVER)
                wire.READ_ROSTER -> {
                    rosterReads++
                    val offset = (payload[10].toInt() and 0xff) or (payload[11].toInt() and 0xff shl 8)
                    when {
                        payload[8].toInt() != 0 -> wire.message(wire.READ_ROSTER, wire.MISSING)
                        over -> wire.rosterResult(0, offset, state = wire.ENDED, bytes = ended, scope = wire.scopeFor(ended))
                        else -> wire.rosterResult(0, offset, bytes = old)
                    }
                }
                else -> wire.message(op, wire.MISSING)
            })
        }
        runFor(20_000)
        assertTrue(owner.state.groupRoster.groups.single().active)
        // A group that stays as it is costs one short question every 10 seconds.
        rosterReads = 0
        runFor(60_000)
        assertTrue(rosterReads in 5..7, "$rosterReads")
        over = true
        runFor(15_000)
        assertTrue(owner.state.groupRoster.groups.single().ended)
        assertFalse(owner.state.groupRoster.busy)
        owner.close()
    }

    @Test
    fun aJoinUnderWayHoldsBackPositionsAndTheGroupCheckForAMinuteAtMost() {
        // I-550 (2026-12-26 bench): the board answered questions about its other groups while it was joining one.
        val wire = GroupRosterResponseFixture
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {})
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val asked = mutableListOf<Int>()
        var step = 0
        var served: UInt? = null
        fun runFor(millis: Long) = repeat((millis / 250).toInt()) {
            f.scheduler.advanceBy(250)
            val frame = f.last()
            if (frame.kind != CompanionGroupConfigurationCodec.REQUEST_KIND || served == frame.exchangeId) return@repeat
            served = frame.exchangeId
            val op = frame.payload[5].toInt()
            asked += op
            f.respond(0x8f, when (op) {
                wire.DISCOVER -> wire.message(wire.DISCOVER)
                wire.READ_ROSTER -> wire.rosterAnswer(frame.payload)
                8 -> wire.message(8) + byteArrayOf(step.toByte(), 1, 0, 0) + byteArrayOf(9, 0, 0, 0, 0, 0, 0, 0)
                else -> wire.message(op, wire.MISSING)
            })
        }
        runFor(20_000)
        asked.clear()
        runFor(20_000)
        assertTrue(13 in asked && wire.READ_ROSTER in asked, "$asked")
        step = 4
        // Skipped while another question is out; the Group tab asks again.
        var tries = 0
        while (!f.runtime.submitBoardGroupAction(V1BoardGroupAction.JoinProgress)) {
            assertTrue(++tries < 20)
            runFor(250)
        }
        runFor(1_000)
        asked.clear()
        runFor(45_000)
        assertTrue(asked.isNotEmpty() && asked.all { it == 11 }, "only the texts: $asked")
        // The phone may never hear how the join ended.
        runFor(30_000)
        assertTrue(13 in asked && wire.READ_ROSTER in asked, "$asked")
        owner.close()
    }

    /** I-501: the group's administrator is asked of the board only without this phone's own record, and only with bit 17. */
    @Test
    fun onlyABoardWithTheFeatureIsAskedWhoAdministersAGroupThisPhoneHasNoRecordOf() {
        val wire = GroupRosterResponseFixture
        val feature = io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_ADMIN
        fun run(known: Boolean, features: ULong): Pair<ConfigurationFixture, Int> {
            var clock: ConfigurationFixture? = null
            val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {},
                groupStore = V1GroupChatStore { clock?.scheduler?.nowMillis ?: 0L },
                answerCompatibility = false, groupAdministratorKnown = { known })
            clock = f
            f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
                io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1, features))
            f.name(); f.clock()
            f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
            f.respond(0x8f, wire.message(wire.DISCOVER))
            for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
            for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
            return f to f.gatt.commands.count {
                groupFrameCodec.decodeFrame(it, 5)?.payload?.getOrNull(5) == wire.GROUP_ADMIN.toByte()
            }
        }
        val all = io.github.nbjelanovic.otprotocol.CompanionFeature.ALL
        val (asked, count) = run(known = false, features = all)
        assertEquals(1, count)
        asked.respond(0x8f, wire.message(wire.GROUP_ADMIN) + wire.groupIdBytes() + 1)
        assertEquals(mapOf(wire.GROUP_ID to true), assertNotNull(asked.owner).state.groupRoster.administers)
        asked.owner?.close()
        for ((known, features) in listOf(true to all, false to (all and feature.mask.inv()))) {
            val (f, none) = run(known, features)
            assertEquals(0, none)
            assertEquals(wire.GROUP_ID, assertNotNull(f.owner).state.groupRoster.groups.single().groupId)
            f.owner?.close()
        }
    }

    /** D-398: a run with a group whose switch is on and a waiting request; returns the operations the device was asked. */
    private fun groupsNearbyRun(device: Boolean, store: V1GroupNearbyStore): List<Int> {
        val wire = GroupRosterResponseFixture
        val feature = io.github.nbjelanovic.otprotocol.CompanionFeature.GROUPS_NEARBY
        val app = io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.APP
        var clock: ConfigurationFixture? = null
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {},
            groupStore = V1GroupChatStore { clock?.scheduler?.nowMillis ?: 0L }, answerCompatibility = false, nearbyStore = store)
        clock = f
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1,
            if (device) app.features or feature.mask else app.features and feature.mask.inv()))
        f.name(); f.clock()
        fun op(command: ByteArray) = groupFrameCodec.decodeFrame(command, 5)?.takeIf { it.kind == 0x0b }?.payload?.get(5)?.toInt()
        val group = wire.groupIdBytes()
        val request = byteArrayOf(7, 0, 0, 0, 0, 0, 0, 0)
        var waiting = true
        var answered = f.gatt.commands.size - 1
        repeat(60) { turn ->
            f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS / 4)
            if (turn == 20) assertEquals(device, f.runtime.submitGroupNearby(V1GroupNearbyAction.Look))
            if (turn == 40) {
                assertEquals(if (device) listOf("Megan") else emptyList(), f.runtime.groupNearbyState().requests.map { it.name })
                assertEquals(device, f.runtime.submitGroupNearby(V1GroupNearbyAction.Approve(7uL, null)))
            }
            while (f.gatt.commands.size > answered) {
                answered = f.gatt.commands.size
                val payload = f.last().payload
                when (val asked = op(f.gatt.commands.last())) {
                    null -> Unit
                    wire.DISCOVER -> f.respond(0x8f, wire.message(asked))
                    wire.READ_ROSTER -> f.respond(0x8f, wire.rosterAnswer(payload))
                    20 -> f.respond(0x8f, wire.message(20) + group + byteArrayOf(1, 1))
                    21 -> f.respond(0x8f, wire.message(21) + 1)
                    22 -> f.respond(0x8f, wire.message(22) + byteArrayOf(payload[8], 0, 0, 0))
                    24 -> f.respond(0x8f, wire.message(24) + ByteArray(58))
                    26 -> f.respond(0x8f, wire.message(26) + if (waiting) byteArrayOf(0, 1, 1, 0) + request + group +
                        "K742".encodeToByteArray() + byteArrayOf(100, 0, 5) + "Megan".encodeToByteArray() else ByteArray(4))
                    27 -> { waiting = false; f.respond(0x8f, wire.message(27) + request + group) }
                    else -> f.respond(0x8f, wire.message(asked, 5))
                }
            }
        }
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        assertEquals(device, f.runtime.groupNearbyState().available)
        val asked = f.gatt.commands.mapNotNull(::op)
        assertTrue(asked.count { it == 11 } > 5, "group texts are still read: $asked")
        f.owner?.close()
        assertEquals(V1GroupNearbyState(), f.runtime.groupNearbyState())
        return asked
    }

    @Test
    fun groupsNearbyShareTheLaneAndADeviceWithoutThemIsNeverAsked() {
        val store = V1GroupNearbyStore { 0L }
        val shown = mutableListOf<String>()
        val gone = mutableListOf<ULong>()
        store.shown = { shown += it.name }
        store.gone = { gone += it }
        val asked = groupsNearbyRun(device = true, store = store)
        assertEquals(listOf("Megan"), shown)
        assertEquals(listOf(7uL), gone)
        assertEquals(1, asked.count { it == 21 })
        assertEquals(1, asked.count { it == 27 })
        assertEquals(1, asked.count { it == 24 })
        assertEquals(emptyList(), groupsNearbyRun(device = false, store = V1GroupNearbyStore { 0L }).filter { it in 20..28 })
    }

    /**
     * I-599: a device with one group and groups nearby that answers everything until [silent]. A text is taken, and the
     * device keeps this phone's request to join.
     */
    private inner class LostLink {
        private val wire = GroupRosterResponseFixture
        private var time: () -> Long = { 0L }
        val nearby = V1GroupNearbyStore { time() }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {},
            groupStore = V1GroupChatStore { time() }, answerCompatibility = false, nearbyStore = nearby, watchBluetooth = true)
        var silent = false
        /** The operation of each group question, and 1 for a status read. */
        val asked = mutableListOf<Int>()
        val texts = mutableListOf<String>()
        private val token = ByteArray(10) { (it + 1).toByte() }
        private var asking = false
        private var served: UInt? = null

        init {
            time = { f.scheduler.nowMillis }
            greet()
            assertNotNull(assertNotNull(f.owner).observe {})
            run(8_000)
            assertEquals(wire.GROUP_ID, f.runtime.boardGroupState().groups.single().groupId)
        }

        private fun greet() {
            val app = io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.APP
            f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
                io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1,
                app.features or io.github.nbjelanovic.otprotocol.CompanionFeature.GROUPS_NEARBY.mask))
            f.name(); f.clock()
            served = null
        }

        fun ready() = f.runtime.state is BleRuntimeState.Ready

        fun run(millis: Long, each: () -> Unit = {}) {
            val end = f.scheduler.nowMillis + millis
            while (f.scheduler.nowMillis < end && ready()) {
                f.scheduler.advanceBy(100)
                if (ready()) { each(); answer() }
            }
        }

        private fun answer() {
            if (f.facade.connections.last().commands.isEmpty()) return
            val frame = f.last()
            if (served == frame.exchangeId) return
            served = frame.exchangeId
            val payload = frame.payload
            asked += if (frame.kind == 0x0b) payload[5].toInt() else frame.kind
            if (silent) return
            when (frame.kind) {
                1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                0x0b -> f.respond(0x8f, when (val op = payload[5].toInt()) {
                    wire.DISCOVER -> wire.message(op)
                    wire.READ_ROSTER -> wire.rosterAnswer(payload)
                    10 -> { texts += payload.decodeToString().takeLast(9); wire.message(op, wire.UNCERTAIN) }
                    20 -> wire.message(op) + wire.groupIdBytes() + byteArrayOf(1, 1)
                    21 -> wire.message(op) + 1
                    22 -> wire.message(op) + byteArrayOf(0, 1, 0, 1) + token + 1 + 5 + "Cabin".encodeToByteArray()
                    23 -> { asking = true; wire.message(op) + token }
                    24 -> wire.message(op) + if (!asking) ByteArray(58) else
                        byteArrayOf(1, 1, 0, 0, 0, 0) + token + byteArrayOf(24, 1) + ByteArray(40)
                    26 -> wire.message(op) + ByteArray(4)
                    else -> wire.message(op, wire.MISSING)
                })
            }
        }

        fun askToJoin() {
            assertTrue(f.runtime.submitGroupNearby(V1GroupNearbyAction.Look))
            run(8_000)
            val cabin = f.runtime.groupNearbyState().groups.single()
            assertTrue(f.runtime.submitGroupNearby(V1GroupNearbyAction.Ask(cabin, false)))
            run(4_000)
            assertEquals(V1GroupAskStep.ASKING, f.runtime.groupNearbyState().ask?.step)
        }

        /** As the page of an open request does. */
        fun poll() { if (f.scheduler.nowMillis % GROUP_NEARBY_POLL_MS == 0L) f.runtime.submitGroupNearby(V1GroupNearbyAction.Poll) }

        fun bluetoothOff() {
            f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
            assertNotNull(f.facade.bluetoothTurnedOff).invoke()
        }

        /** Bluetooth comes back, the saved device is found, and it answers again. */
        fun bluetoothOn() {
            f.facade.preflight = BlePreflight()
            val scans = f.facade.returningOwnerScans.size
            assertNotNull(f.facade.bluetoothTurnedOn).invoke()
            assertEquals(scans + 1, f.facade.returningOwnerScans.size)
            f.facade.returningOwnerScans.last().emit(BleScanEvent.Candidate(CANDIDATE.copy(publicLabel="Trail-23ABCD")))
            f.facade.returningOwnerScans.last().emit(BleScanEvent.Complete)
            silent = false
            f.negotiate(18u)
            greet()
        }
    }

    @Test
    fun bluetoothOffIsALostConnectionAndARequestToJoinIsStillThereAfterwards() {
        val link = LostLink()
        link.askToJoin()
        val old = link.f.facade.connections.last()
        link.bluetoothOff()
        assertIs<BleRuntimeState.Reconnecting>(link.f.runtime.state)
        assertTrue(old.closed)
        // Going off is said twice (turning off, off); the second one finds nothing to end.
        assertNotNull(link.f.facade.bluetoothTurnedOff).invoke()
        assertIs<BleRuntimeState.Reconnecting>(link.f.runtime.state)
        link.f.scheduler.advanceBy(32_000)
        assertEquals(BleRuntimeBlock.BLUETOOTH_DISABLED, assertIs<BleRuntimeState.Blocked>(link.f.runtime.state).reason)
        link.asked.clear()
        link.bluetoothOn()
        link.run(10_000)
        assertEquals(V1GroupAskStep.ASKING, link.f.runtime.groupNearbyState().ask?.step)
        assertTrue(24 in link.asked && 23 !in link.asked, "it is read, not sent again: ${link.asked}")
        link.f.owner?.close()
    }

    @Test
    fun aTextWaitingWhenBluetoothGoesOffGoesOnceWhenItIsBack() {
        val link = LostLink()
        link.silent = true
        val before = link.asked.size
        // A question is out and unanswered, so the text has to wait.
        repeat(400) { if (link.asked.size == before) link.run(100) }
        assertTrue(link.asked.size > before)
        assertTrue(link.f.runtime.submitGroupText(GroupRosterResponseFixture.GROUP_ID, "Meet here"))
        assertTrue(link.texts.isEmpty())
        link.bluetoothOff()
        assertIs<BleRuntimeState.Reconnecting>(link.f.runtime.state)
        link.f.scheduler.advanceBy(32_000)
        assertTrue(link.texts.isEmpty())
        link.bluetoothOn()
        link.run(15_000)
        assertEquals(listOf("Meet here"), link.texts)
        link.f.owner?.close()
    }

    @Test
    fun bluetoothOffAndOnLeavesADisconnectThePersonConfirmed() {
        val f = SavedBoardFixture(watchBluetooth = true)
        f.connect(f.findBoard(), 17)
        f.runtime.disconnectAndStay()
        val scans = f.facade.returningOwnerScans.size
        f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        assertNotNull(f.facade.bluetoothTurnedOff).invoke()
        f.facade.preflight = BlePreflight()
        assertNotNull(f.facade.bluetoothTurnedOn).invoke()
        f.scheduler.advanceBy(10 * 60_000L)
        assertEquals(scans, f.facade.returningOwnerScans.size)
        assertEquals(1, f.facade.connections.size)
    }

    @Test
    fun theOpenRequestPageNeverKeepsAnUnansweredQuestionAlive() {
        // 2026-12-29 bench: Android closed the connection without a word, and each Poll of the page gave the question
        // that was out its full time again. Nothing more was asked, for minutes.
        val link = LostLink()
        link.askToJoin()
        link.silent = true
        link.asked.clear()
        link.run(15_000) { link.poll() }
        assertTrue(link.asked.size in 2..4, "each question has its own 6 s: ${link.asked}")
        link.run(15_000) { link.poll() }
        assertIs<BleRuntimeState.Reconnecting>(link.f.runtime.state)
        link.f.owner?.close()
    }

    @Test
    fun aGroupReadThatStartsAgainHasATimeLimitToo() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {})
        f.name(); f.clock()
        f.scheduler.advanceBy(0)
        f.respond(0x8f, GroupRosterResponseFixture.message(GroupRosterResponseFixture.DISCOVER))
        assertEquals(GroupRosterResponseFixture.READ_ROSTER, f.last().payload[5].toInt())
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS)  // read again by itself (I-454)
        assertEquals(GroupRosterResponseFixture.READ_ROSTER, f.last().payload[5].toInt())
        assertTrue(f.runtime.boardGroupState().busy)
        f.scheduler.advanceBy(BOARD_REQUEST_TIMEOUT_MILLIS)
        assertFalse(f.runtime.boardGroupState().busy)
        f.owner?.close()
    }

    @Test
    fun aDeviceNotHeardWhileTheAppKeepsAskingIsReconnected() {
        for (refused in listOf(false, true)) {
            val link = LostLink()
            link.silent = true
            // Refused: the phone takes no writes any more and gives no event for it.
            if (refused) link.f.facade.connections.last().writeResult = false
            link.run(LINK_SILENT_MILLIS / 2)
            assertTrue(link.ready())
            link.run(LINK_SILENT_MILLIS)
            assertIs<BleRuntimeState.Reconnecting>(link.f.runtime.state, "refused: $refused")
            link.f.owner?.close()
        }
    }

    @Test
    fun aDeviceThatAnswersNowAndThenIsNeverTakenForLost() {
        val link = LostLink()
        repeat(6) {
            link.silent = true
            link.run(15_000)
            link.silent = false
            link.run(8_000)
            assertTrue(link.ready())
        }
        assertEquals(1, link.f.facade.connections.size)
        link.f.owner?.close()
    }

    /** D-426: a run with a group, the device answering every group question; returns the operations it was asked. */
    private fun serverChatRun(app: Boolean, device: Boolean, store: V1ServerChatStore?, unsupported: Boolean = false): List<Int> {
        val wire = GroupRosterResponseFixture
        val feature = io.github.nbjelanovic.otprotocol.CompanionFeature.SERVER_DIRECT
        val normal = io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.APP
        var clock: ConfigurationFixture? = null
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {},
            groupStore = V1GroupChatStore { clock?.scheduler?.nowMillis ?: 0L }, answerCompatibility = false,
            serverStore = store, appSide = if (app) normal.copy(features = normal.features or feature.mask) else normal)
        clock = f
        val said = checkNotNull(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.decodeRequest(f.last().payload))
        assertEquals(app, said.features and feature.mask != 0uL)
        f.compatible(io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1,
            normal.features or if (device) feature.mask else 0uL))
        f.name(); f.clock()
        fun op(command: ByteArray) = groupFrameCodec.decodeFrame(command, 5)?.takeIf { it.kind == 0x0b }?.payload?.get(5)?.toInt()
        val words = "Welcome".encodeToByteArray()
        val group = wire.groupIdBytes()
        var answered = f.gatt.commands.size - 1 // the group list is asked for already
        var off = false
        repeat(60) { turn ->
            f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS / 4)
            // What the chat screen asks for goes through the same lane.
            val state = f.runtime.serverChatState()
            if (turn == 40) {
                val id = state.chats.singleOrNull()?.messages?.singleOrNull()?.id
                val ready = state.known == setOf(wire.GROUP_ID)
                assertEquals(ready, f.runtime.submitServerChat(V1ServerChatAction.Send(wire.GROUP_ID, "On my way")))
                if (ready) {
                    assertTrue(f.runtime.submitServerChat(V1ServerChatAction.Seen(wire.GROUP_ID, checkNotNull(id))))
                    assertFalse(f.runtime.submitServerChat(V1ServerChatAction.Delete(wire.GROUP_ID)))
                }
            }
            if (turn == 50) f.runtime.submitServerChat(V1ServerChatAction.Turn(wire.GROUP_ID, false))
            while (f.gatt.commands.size > answered) {
                answered = f.gatt.commands.size
                val payload = f.last().payload
                when (val asked = op(f.gatt.commands.last())) {
                    null -> Unit
                    wire.DISCOVER -> f.respond(0x8f, wire.message(asked))
                    wire.READ_ROSTER -> f.respond(0x8f, wire.rosterAnswer(payload))
                    29 -> if (unsupported) f.gatt.emit(BleGattEvent.CommandNotSupported)
                        else f.respond(0x8f, wire.message(29) + group + byteArrayOf(9, 0, 0, 0, if (off) 7 else 11, 0, 0, 0, 0, 0))
                    30 -> { off = true; f.respond(0x8f, wire.message(30) + group + 0) }
                    31 -> f.respond(0x8f, wire.message(31) + group + byteArrayOf(9, 0, 0, 0, 1, 0, 0, 0))
                    32 -> f.respond(0x8f, if (payload[12].toInt() != 0) wire.message(32, 5)
                        else wire.message(32) + byteArrayOf(7, 0, 0, 0, 1, 0, 0, 0) + group +
                            byteArrayOf(9, 0, 0, 0, 1, 0, 0, 0, 0, words.size.toByte()) + words)
                    else -> f.respond(0x8f, wire.message(asked, 5))
                }
            }
        }
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        // A text sent again takes the old one's place only when it was taken.
        f.runtime.serverChatState().chats.singleOrNull()?.messages?.lastOrNull()?.let {
            assertFalse(f.runtime.submitServerChat(V1ServerChatAction.Send(wire.GROUP_ID, "On my way", it.id)))
        }
        val asked = f.gatt.commands.mapNotNull(::op)
        assertTrue(asked.count { it == 11 } > 5, "group texts are still read: $asked")
        f.owner?.close()
        // Without a connection the choice is kept for the next one, and nothing can be sent.
        if (store?.chat(wire.GROUP_ID)?.turnedOff == true) {
            assertTrue(f.runtime.submitServerChat(V1ServerChatAction.Turn(wire.GROUP_ID, true)))
            assertTrue(assertNotNull(store.chat(wire.GROUP_ID)).turnDue)
            assertFalse(f.runtime.submitServerChat(V1ServerChatAction.Send(wire.GROUP_ID, "Too late")))
            assertTrue(f.runtime.submitServerChat(V1ServerChatAction.Turn(wire.GROUP_ID, false)))
        }
        return asked
    }

    @Test
    fun textsWithAServerAreReadOnlyWhenBothSidesHaveThem() {
        val store = V1ServerChatStore { 0L }
        val asked = serverChatRun(app = true, device = true, store = store)
        assertTrue(29 in asked && 32 in asked, "$asked")
        val chat = assertNotNull(store.chat(GroupRosterResponseFixture.GROUP_ID))
        assertTrue(chat.live && chat.off && chat.turnedOff)
        assertEquals(listOf("Welcome", "On my way"), chat.messages.map { it.text })
        assertEquals(chat.messages.first().id, chat.seenId)
        assertEquals(V1ServerReadPosition(7u, 1u), store.position)
        assertEquals(listOf(30, 31), asked.filter { it == 30 || it == 31 }.distinct().sorted())
        assertEquals(V1ServerTextState.UNKNOWN, chat.messages.last { !it.incoming }.state)
        for ((app, device) in listOf(true to false, false to true, false to false))
            assertEquals(emptyList(), serverChatRun(app, device, V1ServerChatStore { 0L }).filter { it in 29..33 })
        // A build without them has no store, and a normal app does not say it has them.
        assertEquals(emptyList(), serverChatRun(app = true, device = true, store = null).filter { it in 29..33 })
        assertFalse(BuildConfig.SERVER_DIRECT)
        assertEquals(0uL, V1ServerDirect.appSide.features and io.github.nbjelanovic.otprotocol.CompanionFeature.SERVER_DIRECT.mask)
        // A device that refuses the command after all is not asked again on this connection.
        assertEquals(1, serverChatRun(app = true, device = true, store = V1ServerChatStore { 0L }, unsupported = true)
            .count { it in 29..33 })
    }

    @Test
    fun aCommandTheBoardDoesNotSupportTurnsItsFeatureOffAndKeepsTheLink() {
        // OT-0632 (firmware #644): a board refuses a well-formed command it lacks with ATT 0x06. The app marks that
        // feature off for this connection, ends the command at once, and keeps the link (no authorization loss).
        val wire = GroupRosterResponseFixture
        var clock: ConfigurationFixture? = null
        val store = V1GroupChatStore { clock?.scheduler?.nowMillis ?: 0L }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, groupStore = store)
        clock = f
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        f.respond(0x8f, wire.message(wire.DISCOVER))
        for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
        for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        assertEquals(wire.GROUP_ID, owner.state.groupRoster.groups.single().groupId)
        fun op(command: ByteArray) = groupFrameCodec.decodeFrame(command, 5)?.payload?.getOrNull(5)?.toInt()
        var answered = f.gatt.commands.size
        repeat(20) {
            if (op(f.gatt.commands.last()) == 18) return@repeat
            if (f.gatt.commands.size > answered) {
                val asked = checkNotNull(op(f.gatt.commands.last()))
                answered = f.gatt.commands.size
                f.respond(0x8f, if (asked == wire.READ_ROSTER) wire.rosterAnswer(f.last().payload)
                    else byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, asked.toByte(), 5, 0))
            }
            if (op(f.gatt.commands.last()) != 18) f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        }
        assertEquals(18, op(f.gatt.commands.last()), "Group Coming asked")
        assertTrue(checkNotNull(f.readySession().configuration?.compatibility).has(
            io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_COMING))
        f.gatt.emit(BleGattEvent.CommandNotSupported)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        val found = checkNotNull(f.readySession().configuration?.compatibility)
        assertFalse(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_COMING))
        assertTrue(found.has(io.github.nbjelanovic.otprotocol.CompanionFeature.GROUP_MESSAGES))
        // Never asked again on this connection; the texts are still read.
        repeat(8) {
            if (f.gatt.commands.size > answered) {
                val asked = checkNotNull(op(f.gatt.commands.last()))
                answered = f.gatt.commands.size
                f.respond(0x8f, if (asked == wire.READ_ROSTER) wire.rosterAnswer(f.last().payload)
                    else byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, asked.toByte(), 5, 0))
            }
            f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        }
        assertEquals(1, f.gatt.commands.count { op(it) == 18 })
        assertTrue(f.gatt.commands.takeLast(3).any { op(it) == 11 })
        // A refusal with nothing out changes nothing.
        f.gatt.emit(BleGattEvent.CommandNotSupported)
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        owner.close()
    }

    @Test
    fun locationStaysOnReadsTheDeviceAndSendsThePhoneFixOnlyWhileTheDeviceHasNone() {
        // I-343 (D-286 to D-291): the device keeps sharing; the phone reads each group's state, runs its GPS only
        // while the device shares and has no fix of its own, and sends Share off even when the lane is busy.
        val wire = GroupRosterResponseFixture
        val gps = FakePhoneFix()
        val wanted = mutableListOf<Boolean>()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, phoneSource = gps,
            onPhoneGpsWanted = { wanted += it })
        f.name(); f.clock()
        f.facade.connections.last().immediate = true
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        f.respond(0x8f, wire.message(wire.DISCOVER))
        for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
        for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        // The group allows sharing, so its state is read from the device at once (version 2, State).
        val first = f.last()
        assertEquals(CompanionLocationCodec.REQUEST_KIND, first.kind)
        assertEquals(listOf(2, 9), listOf(first.payload[0].toInt(), first.payload[1].toInt()))
        assertFalse(gps.running)

        val locationFrames = mutableListOf<ByteArray>()
        var served: UInt? = null
        fun serve(flags: Int) {
            repeat(50) {
                val frame = f.last()
                if (frame.exchangeId == served) return
                served = frame.exchangeId
                when (frame.kind) {
                    CompanionGroupConfigurationCodec.REQUEST_KIND ->
                        f.respond(0x8f, if (frame.payload[5].toInt() == wire.READ_ROSTER) wire.rosterAnswer(frame.payload)
                            else byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, frame.payload[5], 5, 0))
                    CompanionLocationCodec.REQUEST_KIND -> {
                        locationFrames += frame.payload
                        val reply = java.nio.ByteBuffer.allocate(28).put(2).put(frame.payload[1]).put(1)
                            .put(flags.toByte()).put(frame.payload, 4, 16).putLong(0).array()
                        f.respond(0x8c, reply)
                    }
                    else -> return
                }
            }
            error("the phone kept asking")
        }
        // The device shares this group and its own GPS has no fix: this phone's GPS starts.
        serve(CompanionLocationFlags.SHARING)
        assertTrue(gps.running)
        assertEquals(listOf(true), wanted)
        val group = f.runtime.boardGroupState().groups.single()
        val authority = assertNotNull(f.runtime.groupLocationAuthority(group))
        assertEquals(V1MySharing.NO_FIX, authority.board.status().sharing)
        assertTrue(authority.board.status().phoneNeeded)

        // A fix goes to the device at once, as an immediate write with no scope.
        gps.fix(33.4512, -112.0741, f.now - 10)
        serve(CompanionLocationFlags.SHARING or CompanionLocationFlags.PHONE_FIX)
        val phone = f.facade.connections.last().immediateCommands.map { assertNotNull(f.codec.decodeFrame(it, 5)).payload }
        assertEquals(1, phone.size)
        assertEquals(listOf(2, 8), listOf(phone.single()[0].toInt(), phone.single()[1].toInt()))
        assertTrue(phone.single().copyOfRange(2, 28).all { it == 0.toByte() })
        assertEquals(V1MySharing.PHONE_GPS, authority.board.status().sharing)

        // Half a minute on, the device has its own fix again: the phone's GPS stops.
        f.now += LOCATION_STATE_EVERY_MS
        f.scheduler.advanceBy(LOCATION_TICK_MILLIS)
        serve(CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX)
        assertFalse(gps.running)
        assertEquals(listOf(true, false), wanted)
        assertEquals(V1MySharing.DEVICE_GPS, authority.board.status().sharing)

        // Request location is for chats only (D-291); Share off goes and the state shows it at once.
        var requested: CompanionLocationStatus? = CompanionLocationStatus.OK
        authority.board.request { requested = it }
        assertNull(requested)
        authority.board.shareOff()
        assertEquals(V1MySharing.OFF, authority.board.status().sharing)
        serve(0)
        assertEquals(7, locationFrames.last()[1].toInt())
        assertEquals(V1MySharing.OFF, authority.board.status().sharing)
        f.owner?.close()
        assertFalse(gps.running)
    }

    /** A connected group that shares location, its first State asked; [serve] answers location and group frames. */
    private class SharingGroup(gps: FakePhoneFix, wanted: MutableList<Boolean>) {
        val wire = GroupRosterResponseFixture
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, phoneSource = gps,
            onPhoneGpsWanted = { wanted += it })
        val locationFrames = mutableListOf<ByteArray>()
        private var served: UInt? = null
        /** Location replies by operation; a missing entry answers OK with [flags]. */
        var statusFor: (Int) -> Int = { 1 }

        init {
            f.name(); f.clock()
            f.facade.connections.last().immediate = true
            f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
            f.respond(0x8f, wire.message(wire.DISCOVER))
            for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
            for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        }

        fun serve(flags: Int) {
            repeat(50) {
                val frame = f.last()
                if (frame.exchangeId == served) return
                served = frame.exchangeId
                when (frame.kind) {
                    CompanionGroupConfigurationCodec.REQUEST_KIND ->
                        f.respond(0x8f, if (frame.payload[5].toInt() == wire.READ_ROSTER) wire.rosterAnswer(frame.payload)
                            else byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, frame.payload[5], 5, 0))
                    CompanionLocationCodec.REQUEST_KIND -> {
                        locationFrames += frame.payload
                        val reply = java.nio.ByteBuffer.allocate(28).put(2).put(frame.payload[1])
                            .put(statusFor(frame.payload[1].toInt()).toByte())
                            .put(flags.toByte()).put(frame.payload, 4, 16).putLong(0).array()
                        f.respond(0x8c, reply)
                    }
                    else -> return
                }
            }
            error("the phone kept asking")
        }

        /** The device's groups read again, now without this group (left, removed or its rule set to Off). */
        fun groupGone() {
            assertTrue(f.runtime.submitBoardGroupAction(V1BoardGroupAction.Refresh))
            f.respond(0x8f, wire.message(wire.DISCOVER))
            repeat(4) { f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING)) }
            assertTrue(f.runtime.boardGroupState().groups.isEmpty())
        }
    }

    @Test
    fun thePhoneGpsStopsAsSoonAsTheLastSharedGroupGoes() {
        // Review of #454 (D-287): a scope that went away must never keep the GPS or the location service type on.
        val gps = FakePhoneFix()
        val wanted = mutableListOf<Boolean>()
        val g = SharingGroup(gps, wanted)
        g.serve(CompanionLocationFlags.SHARING)
        assertTrue(gps.running)
        assertEquals(listOf(true), wanted)
        g.groupGone()
        // No fix and no location answer arrive: the next tick alone stops it.
        g.f.scheduler.advanceBy(LOCATION_TICK_MILLIS)
        assertFalse(gps.running)
        assertEquals(listOf(true, false), wanted)
        g.f.owner?.close()
    }

    @Test
    fun theLocationTypeIsAskedForOnlyWhenThePhoneGpsReallyStarted() {
        val gps = FakePhoneFix().apply { startResult = false }
        val wanted = mutableListOf<Boolean>()
        val g = SharingGroup(gps, wanted)
        g.serve(CompanionLocationFlags.SHARING)
        assertFalse(gps.running)
        assertTrue(wanted.isEmpty(), "no location type while the GPS could not start")
        // Allowed later (permission granted): the next tick starts it, and only then is the type added.
        gps.startResult = true
        g.f.scheduler.advanceBy(LOCATION_TICK_MILLIS)
        assertTrue(gps.running)
        assertEquals(listOf(true), wanted)
        g.f.owner?.close()
    }

    @Test
    fun shareOffIsSentAgainUntilTheDeviceTakesItAndNoLateAnswerShowsSharingOn() {
        val gps = FakePhoneFix()
        val g = SharingGroup(gps, mutableListOf())
        g.serve(CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX)
        val group = g.f.runtime.boardGroupState().groups.single()
        val board = assertNotNull(g.f.runtime.groupLocationAuthority(group)).board
        assertEquals(V1MySharing.DEVICE_GPS, board.status().sharing)
        // The device cannot store the off yet: it is sent again 2 s later, until it says OK.
        g.statusFor = { op -> if (op == 7) 3 else 1 }
        board.shareOff()
        g.serve(CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX)
        val offs = { g.locationFrames.count { it[1].toInt() == 7 } }
        assertEquals(1, offs())
        // A late answer that still says "sharing" never shows it on again.
        assertEquals(V1MySharing.OFF, board.status().sharing)
        g.f.now += LOCATION_OFF_RETRY_MS
        g.f.scheduler.advanceBy(LOCATION_TICK_MILLIS)
        g.statusFor = { 1 }
        g.serve(CompanionLocationFlags.BOARD_FIX)
        assertEquals(2, offs())
        assertEquals(V1MySharing.OFF, board.status().sharing)
        g.f.now += LOCATION_OFF_RETRY_MS
        g.f.scheduler.advanceBy(LOCATION_TICK_MILLIS)
        g.serve(CompanionLocationFlags.BOARD_FIX)
        assertEquals(2, offs(), "taken: not sent again")
        g.f.owner?.close()
    }

    private class FakePhoneFix : V1PhoneFixSource {
        var running = false
        var startResult = true
        private var onFix: ((Double, Double, Long) -> Unit)? = null
        override fun start(onFix: (latitude: Double, longitude: Double, capturedAtMs: Long) -> Unit): Boolean {
            if (!startResult) return false
            running = true
            this.onFix = onFix
            return true
        }
        override fun stop() { running = false; onFix = null }
        fun fix(latitude: Double, longitude: Double, at: Long) = onFix?.invoke(latitude, longitude, at)
    }

    @Test
    fun aGroupTextTappedWhileTheBoardStatusIsReadGoesOnceTheReadEnds() {
        // I-331 (the group twin of I-330, 2026-12-11): a group text or quick status tapped while the phone read the
        // board's status (a snapshot about every half minute while a screen is open) was turned away by the runtime,
        // and the group chat kept the text with no word on screen and nothing in any log.
        val wire = GroupRosterResponseFixture
        val store = V1GroupChatStore()
        val refused = mutableListOf<V1GroupSendGuard>()
        store.sendRefused = { refused += it }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, groupStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        // The groups are read once after connecting.
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS)
        f.respond(0x8f, wire.message(wire.DISCOVER))
        for (offset in wire.rosterBytes().indices step 42) f.respond(0x8f, wire.rosterResult(0, offset))
        for (slot in 1..3) f.respond(0x8f, wire.message(wire.READ_ROSTER, wire.MISSING))
        assertEquals(wire.GROUP_ID, owner.state.groupRoster.groups.single().groupId)
        // The group chat is on screen, so the board's status is read every half minute on the same lane.
        val observation = checkNotNull(owner.observe {})

        // The board: group texts taken and answered, status reads answered unless held.
        var holdStatus = false
        val taken = mutableListOf<String>()
        fun header(operation: Int, status: Int) = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, operation.toByte(), status.toByte(), 0)
        fun le(size: Int, operation: Int) = java.nio.ByteBuffer.allocate(size).order(java.nio.ByteOrder.LITTLE_ENDIAN)
            .put(header(operation, 0))
        fun board(payload: ByteArray): ByteArray = when (val operation = payload[5].toInt()) {
            10 -> {
                taken += payload.copyOfRange(17, payload.size).decodeToString()
                le(22, 10).putLong(wire.GROUP_ID.toLong()).putInt(taken.size).put(1).put(0).array()
            }
            12 -> {
                val number = java.nio.ByteBuffer.wrap(payload, 16, 4).order(java.nio.ByteOrder.LITTLE_ENDIAN).int
                le(24, 12).putLong(wire.GROUP_ID.toLong()).putInt(number).put(1).put(0).put(1).put(0).array()
            }
            11, 13, 18 -> header(operation, 5)
            wire.READ_ROSTER -> wire.rosterAnswer(payload)
            else -> error("unexpected group request $operation")
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    CompanionGroupConfigurationCodec.REQUEST_KIND -> f.respond(0x8f, board(frame.payload))
                    1 -> if (!holdStatus) f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        val help = V1QuickStatusComposer.label(CompanionQuickStatus.NEED_ASSISTANCE)
        val ok = V1QuickStatusComposer.label(CompanionQuickStatus.OK)
        runFor(10_000)

        // A group text and Need assistance are tapped while the board's status is being read.
        holdStatus = true
        repeat(40) { if (f.last().kind != 1) runFor(1_000) }
        assertEquals(1, f.last().kind, "the status read holds the shared lane")
        val typed = "Camp at 6"
        assertTrue(owner.submitGroupText(wire.GROUP_ID, typed), "kept to go next, not turned away")
        assertTrue(owner.submitGroupText(wire.GROUP_ID, help), "Need assistance always goes")
        assertNull(owner.state.groupChat.notice)
        assertEquals(listOf(V1GroupHold.QUEUED, V1GroupHold.QUEUED), owner.state.groupChat.messages.map { it.hold })
        assertTrue(taken.isEmpty(), "nothing is written while the read holds the lane")
        // The read ends: what waited goes at once, Need assistance first, each once.
        holdStatus = false
        f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
        serve()
        assertEquals(help, taken.first(), "Need assistance goes first")
        // The typed one goes once a member has Need assistance.
        runFor(10_000)
        assertEquals(listOf(typed, help), owner.state.groupChat.messages.filter { !it.incoming }.map { it.text }, "in the order written")
        assertTrue(owner.state.groupChat.messages.all { it.hold == null })
        assertEquals(listOf(help, typed), taken, "never sent twice")
        assertTrue(refused.isEmpty(), "nothing was turned away")

        // D-481: a text still waiting when the link drops never left the phone: it stays queued there.
        holdStatus = true
        repeat(40) { if (f.last().kind != 1) runFor(1_000) }
        assertTrue(owner.submitGroupText(wire.GROUP_ID, "Late text"))
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        val late = f.runtime.groupChatState().messages.last()
        assertEquals("Late text" to V1GroupHold.QUEUED, late.text to late.hold)
        assertNull(f.runtime.groupChatState().notice)
        // It can be changed and deleted without a connection; one the device has can't.
        assertTrue(f.runtime.submitGroupQueue(V1GroupQueueAction.Edit(wire.GROUP_ID, late.id, "Later text")))
        assertEquals("Later text", f.runtime.groupChatState().messages.last().text)
        assertTrue(f.runtime.submitGroupQueue(V1GroupQueueAction.Delete(wire.GROUP_ID, late.id)))
        assertFalse(f.runtime.submitGroupQueue(V1GroupQueueAction.Delete(wire.GROUP_ID, f.runtime.groupChatState().messages.last().id)))
        assertEquals(2, f.runtime.groupChatState().messages.size)
        // With no connection a Send says why, and that is logged too; nothing went.
        assertFalse(f.runtime.submitGroupText(wire.GROUP_ID, ok))
        assertEquals(V1GroupSendGuard.NOT_CONNECTED.notice, f.runtime.groupChatState().notice)
        assertEquals(listOf(V1GroupSendGuard.NOT_CONNECTED), refused)
        assertEquals(listOf(help, typed), taken)
        observation.close()
        owner.close()
    }

    @Test
    fun directChatReadsTheBoardsChatsThenStartsWithACodeAndAsksForTheReview() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> })
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        // Task 6: right after connecting, the board's 8 chats and 16 blocked devices are read (OTDC on 0x0c).
        repeat(8) { slot ->
            assertEquals(0x0c, f.last().kind)
            assertEquals(CompanionDirectOperation.READ.wire.toByte(), f.last().payload[5])
            f.respond(0x90, BleDirectSessionTest.readEmpty(slot))
        }
        repeat(16) { slot ->
            assertEquals(CompanionDirectOperation.READ_BLOCKED.wire.toByte(), f.last().payload[5])
            f.respond(0x90, BleDirectSessionTest.blocked(slot, null))
        }
        assertEquals(true, owner.state.directChat.available)
        val writes = f.gatt.commands.size
        f.scheduler.advanceBy(DIRECT_POLL_MILLIS * 3)
        assertEquals(writes, f.gatt.commands.size, "no chats and no invitation: nothing to ask")
        assertTrue(owner.submitDirectAction(V1DirectAction.StartChat))
        assertEquals(CompanionDirectOperation.BEGIN.wire.toByte(), f.last().payload[5])
        f.respond(0x90, byteArrayOf(0x4f, 0x54, 0x44, 0x43, 1, 1, 0, 0))
        assertIs<V1DirectInvite.Waiting>(owner.state.directChat.invite)
        f.scheduler.advanceBy(DIRECT_POLL_FAST_MILLIS)
        assertEquals(CompanionDirectOperation.REVIEW.wire.toByte(), f.last().payload[5])
        owner.close()
    }

    @Test
    fun watchingForApprovalsIsTakenWhileThePairingRequestIsStillOut() {
        // I-327, 2026-12-11 bench: the Pair two devices screen asks to watch for approvals the moment its request goes
        // out. The runtime turned the ask away while that request was pending, so no Approve card came until the screen
        // was opened again (a tab switch).
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, pairingResults = true, directChat = { _, _ -> })
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        repeat(8) { slot -> f.respond(0x90, BleDirectSessionTest.readEmpty(slot)) }
        repeat(16) { slot -> f.respond(0x90, BleDirectSessionTest.blocked(slot, null)) }
        assertTrue(f.runtime.submitAction(pairingRequest()))
        assertEquals(BoardPairingState.Waiting, f.pairingState())
        assertTrue(owner.submitDirectAction(V1DirectAction.WatchApprovals(true)))
        f.pairingResult(CompanionActionDisposition.ADMITTED)
        val before = f.gatt.commands.size
        f.scheduler.advanceBy(DIRECT_POLL_FAST_MILLIS)
        val asked = f.gatt.commands.drop(before).mapNotNull { f.codec.decodeFrame(it, 5) }
            .filter { it.kind == 0x0c }.map { it.payload[5] }
        assertEquals(listOf(CompanionDirectOperation.APPROVAL.wire.toByte()), asked, "the device's approval slot is read")
        owner.close()
    }

    @Test
    fun aTextTappedWhileTheBoardStatusIsReadGoesOnceTheReadEndsAfterABoardRestart() {
        // I-330, 2026-12-11 PM bench (Note20 with board A, pack bc6179a9): a Ready chat; texts left unanswered while
        // board B was away; board B back; board A restarted. Then two typed texts did nothing, with no word on screen or
        // in any log. Both taps (16:16:09, 16:17:21) came while the phone read board A's status (board A's log: a
        // snapshot and two parameter pages, about 3 s every half minute), and the runtime turned the chat's request
        // away. I'm OK (16:18:23) and the next Send (16:19:34) came between two reads and went.
        var clock: () -> Long = { 0L }
        val store = V1DirectChatStore { clock() }.also { it.elapsedMillis = { clock() } }
        val refused = mutableListOf<V1DirectSendGuard>()
        store.sendRefused = { refused += it }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        clock = { f.scheduler.nowMillis }
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        // The chat is on screen, so the board's status is read every half minute on the same lane.
        val observation = checkNotNull(owner.observe {})

        // Board A as the phone sees it, and board B behind it (away or back).
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        var generation = 3uL
        var peerAway = false
        var holdStatus = false
        val waitingForPeer = linkedSetOf<UInt>()
        val delivered = hashSetOf<UInt>()
        val inbox = ArrayDeque<String>()
        var serial = 0u
        val taken = mutableListOf<String>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun le(bytes: ByteArray) = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.READY.wire.toByte(); le(it).putLong(12, generation.toLong())
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.Send -> {
                taken += c.text.text
                if (peerAway) waitingForPeer += c.text.messageId else delivered += c.text.messageId
                result(8, CompanionDirectOperation.SEND)
            }
            is CompanionDirectCommand.SendFirst -> {  // I-563: this board has it
                taken += c.text.text
                if (peerAway) waitingForPeer += c.text.messageId else delivered += c.text.messageId
                result(8, CompanionDirectOperation.SEND_FIRST)
            }
            is CompanionDirectCommand.PollDelivery -> result(24, CompanionDirectOperation.DELIVERY).also {
                // Board B has it and its phone collected it, or board A still waits for board B.
                it[9] = (if (c.messageId in delivered) CompanionDirectDelivery.COLLECTED else CompanionDirectDelivery.QUEUED)
                    .wire.toByte()
                le(it).putLong(12, generation.toLong()).putInt(20, c.messageId.toInt())
            }
            is CompanionDirectCommand.PollReceived -> inbox.removeFirstOrNull()?.let { body ->
                val bytes = body.encodeToByteArray()
                serial++
                result(28 + bytes.size, CompanionDirectOperation.RECEIVED).also {
                    le(it).putLong(12, generation.toLong()).putInt(20, serial.toInt()).putInt(24, (0x9000u + serial).toInt())
                    bytes.copyInto(it, 28)
                }
            } ?: result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.Collected -> result(8, CompanionDirectOperation.COLLECTED)
            // D-306: a chat whose text went unanswered is restarted by itself; this board knows no contact secret.
            is CompanionDirectCommand.Again -> result(8, CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE)
            else -> error("unexpected $c")
        }
        // Answer the newest request once: chat requests by board A, status reads unless held.
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    1 -> if (!holdStatus) f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        fun send(text: String) = owner.submitDirectAction(V1DirectAction.Send(binding, text)).also { serve() }
        val chat = { owner.state.directChat.chats.single() }
        val help = V1DirectChatRules.assistanceLabel

        serve()
        assertTrue(chat().conversation.composerEnabled)
        // A Ready chat: a text each way.
        assertTrue(send("pm text 1 from note20"))
        inbox += "pm text 1 from s24"
        runFor(10_000)
        // Board B is away: the first text stays on its way and the others are queued (D-428).
        peerAway = true
        assertTrue(send("board b off 1"))
        assertTrue(send("board b off 2"))
        runFor(70_000)
        assertTrue(send("board b off 3"))
        assertEquals(2, chat().queue.queued)
        assertFalse("board b off 2" in taken)
        // Board B is back: the held texts reach it, one after the other.
        peerAway = false
        delivered += waitingForPeer
        waitingForPeer.clear()
        inbox += "back after b restart"
        runFor(30_000)
        assertFalse(chat().queue.waits)
        assertEquals(listOf("board b off 1", "board b off 2", "board b off 3"), taken.filter { it.startsWith("board b") }.distinct())
        // Board A restarts (16:15:22): the link drops, comes back, and the chat is Ready again under new keys.
        val connections = f.facade.connections.size
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        repeat(20) { if (f.facade.connections.size == connections) f.scheduler.runNext() }
        generation = 4uL
        f.negotiate(18u); f.name(); f.clock()
        serve()
        inbox += "after a restart from s24"
        runFor(5_000)
        assertEquals(4uL, chat().conversation.generation)
        assertTrue(chat().conversation.composerEnabled)
        assertFalse(chat().queue.waits)

        // 16:16:09 and 16:17:21: Send is tapped while the board's status is being read.
        holdStatus = true
        repeat(40) { if (f.last().kind != 1) runFor(1_000) }
        assertEquals(1, f.last().kind, "the status read holds the shared lane")
        val typed = "after a restart from note20"
        assertTrue(owner.submitDirectAction(V1DirectAction.Send(binding, typed)), "kept to go next, not turned away")
        assertTrue(owner.submitDirectAction(V1DirectAction.Send(binding, help)), "D-276: quick statuses always go")
        assertNull(owner.state.directChat.noticeFor(binding))
        assertEquals(listOf(typed, help), chat().messages.takeLast(2).map { it.text })
        assertFalse(typed in taken)
        // The read ends: Need assistance goes at once, the text once that arrived.
        holdStatus = false
        f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
        serve()
        assertTrue(help in taken)
        val reached = { !chat().queue.waits }
        repeat(60) { if (!reached()) runFor(1_000) }
        assertTrue(reached(), "both reached board B")
        assertEquals(listOf(help, typed), taken.takeLast(2))
        assertEquals(emptyList(), refused, "nothing was turned away")
        observation.close()
        owner.close()
    }

    @Test
    fun aTextWrittenWhileThisPhonesDeviceIsOffGoesOnceWhenItIsBack() {
        // I-442 (2026-12-21 bench, A10 R7): board A off, phone A writes `r3`; Send was turned off. D-264: the phone
        // keeps the text ("Failed sending. Will retry.") and it goes by itself, once, when board A is back.
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        val taken = mutableListOf<String>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun le(bytes: ByteArray) = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.READY.wire.toByte(); le(it).putLong(12, 3L)
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.Send -> { taken += c.text.text; result(8, CompanionDirectOperation.SEND) }
            is CompanionDirectCommand.PollDelivery -> result(24, CompanionDirectOperation.DELIVERY).also {
                it[9] = CompanionDirectDelivery.COLLECTED.wire.toByte()
                le(it).putLong(12, 3L).putInt(20, c.messageId.toInt())
            }
            is CompanionDirectCommand.PollReceived -> result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.Collected -> result(8, CompanionDirectOperation.COLLECTED)
            else -> error("unexpected $c")
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.closed || connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        val chat = { owner.state.directChat.chats.single() }
        serve()
        assertTrue(chat().conversation.composerEnabled)

        // Board A is switched off: the link drops and the phone looks for it.
        val connections = f.facade.connections.size
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        assertFalse(f.runtime.state is BleRuntimeState.Ready)
        assertTrue(owner.submitDirectAction(V1DirectAction.Send(binding, "r3")), "kept, not turned away")
        val kept = chat().messages.last()
        assertEquals("r3", kept.text)
        assertEquals("Failed sending. Will retry.", V1DirectChatRules.deliveryText(kept, deviceOff = true))
        assertNull(owner.state.directChat.noticeFor(binding))
        assertFalse("r3" in taken)

        // About a minute later board A is back: the chat is Ready again and `r3` goes by itself, once.
        repeat(20) { if (f.facade.connections.size == connections) f.scheduler.runNext() }
        f.negotiate(18u); f.name(); f.clock()
        serve()
        runFor(10_000)
        assertEquals(listOf("r3"), taken, "sent once, after the reconnect")
        assertTrue(V1DirectQueue.acknowledged(chat().messages.last()), "it reached the other phone")
        observation.close()
        owner.close()
    }

    @Test
    fun textTurnsNeverHoldUpGroupLocationOrStatusReads() {
        // I-527: texts now take every other chat poll and each one read asks for the next. With a text always waiting
        // (more than any device holds) and every answer taking 0.2 s, the other reads still get the lane, one request
        // at a time.
        val wire = GroupRosterResponseFixture
        var clock: () -> Long = { 0L }
        val store = V1DirectChatStore { clock() }.also { it.elapsedMillis = { clock() } }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, directChat = { _, _ -> },
            directStore = store, groupStore = V1GroupChatStore { clock() })
        clock = { f.scheduler.nowMillis }
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val asked = mutableListOf<Pair<Long, String>>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun le(bytes: ByteArray) = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.READY.wire.toByte(); le(it).putLong(12, 3L)
                    ByteArray(32) { i -> (i + 1).toByte() }.copyInto(it, 20)
                    ByteArray(32) { i -> (i + 0x41).toByte() }.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.PollReceived -> "again".encodeToByteArray().let { body ->
                result(28 + body.size, CompanionDirectOperation.RECEIVED).also {
                    val id = c.after.toInt() + 1
                    le(it).putLong(12, 3L).putInt(20, id).putInt(24, id)
                    body.copyInto(it, 28)
                }
            }
            is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.Collected -> result(8, CompanionDirectOperation.COLLECTED)
            else -> error("unexpected $c")
        }
        fun group(payload: ByteArray): ByteArray = when (val op = payload[5].toInt()) {
            wire.DISCOVER -> wire.message(wire.DISCOVER)
            wire.READ_ROSTER -> if (payload[8].toInt() != 0) wire.message(wire.READ_ROSTER, wire.MISSING)
                else wire.rosterResult(0, le(payload).getShort(10).toInt())
            else -> wire.message(op, wire.MISSING)  // no text, no position
        }
        var served: UInt? = null
        val start = f.scheduler.nowMillis
        while (f.scheduler.nowMillis < start + 120_000L) {
            f.scheduler.advanceBy(200)
            val frame = f.last()
            if (served == frame.exchangeId) continue
            val writes = f.gatt.commands.size
            served = frame.exchangeId
            when (frame.kind) {
                0x0c -> {
                    val c = checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))
                    asked += f.scheduler.nowMillis to c.javaClass.simpleName
                    f.respond(0x90, board(c))
                }
                0x0b -> {
                    asked += f.scheduler.nowMillis to "group ${frame.payload[5]}"
                    f.respond(0x8f, group(frame.payload))
                }
                1 -> {
                    asked += f.scheduler.nowMillis to "status"
                    f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                }
                else -> error("unexpected request kind ${frame.kind}")
            }
            assertTrue(f.gatt.commands.size <= writes + 1, "one request at a time")
        }
        fun longestGap(name: String): Long {
            val times = listOf(start) + asked.filter { it.second == name }.map { it.first } + (start + 120_000L)
            return times.zipWithNext { a, b -> b - a }.max()
        }
        assertTrue(asked.count { it.second == "Collected" } > 50, "texts keep coming")
        assertTrue(longestGap("group 11") <= 15_000L, "group texts: ${longestGap("group 11")} ms at worst")
        assertTrue(longestGap("group 13") <= 25_000L, "group positions: ${longestGap("group 13")} ms at worst")
        assertTrue(longestGap("status") <= STATUS_REFRESH_INTERVAL_MILLIS + 5_000L, "status: ${longestGap("status")} ms at worst")
        observation.close()
        owner.close()
    }

    /**
     * I-511: the first [seconds] of a connection with one Ready chat and one group. A chat answer takes 0.2 s, a group
     * answer 0.6 s. The other side's chat restart reaches the device [restartAt] ms after connecting; [texts]: a text
     * always waits. What was asked and when, from connecting.
     */
    private fun afterReconnect(restartAt: Long?, texts: Boolean, seconds: Int = 40): List<Pair<Long, String>> {
        val wire = GroupRosterResponseFixture
        var clock: () -> Long = { 0L }
        val store = V1DirectChatStore { clock() }.also { it.elapsedMillis = { clock() }; it.startReads = true }
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, groupChat = {}, directChat = { _, _ -> },
            directStore = store, groupStore = V1GroupChatStore { clock() })
        clock = { f.scheduler.nowMillis }
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val start = f.scheduler.nowMillis
        fun since() = f.scheduler.nowMillis - start
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun le(bytes: ByteArray) = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        var begun = false
        fun board(c: CompanionDirectCommand, payload: ByteArray): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.READY.wire.toByte(); le(it).putLong(12, 3L)
                    ByteArray(32) { i -> (i + 1).toByte() }.copyInto(it, 20)
                    ByteArray(32) { i -> (i + 0x41).toByte() }.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            CompanionDirectCommand.ReadStart -> if (restartAt == null || begun || since() < restartAt)
                result(8, CompanionDirectOperation.START, CompanionDirectStatus.BUSY)
                else result(8 + 32, CompanionDirectOperation.START).also {
                    it[8] = CompanionDirectRole.JOIN.wire.toByte(); it[9] = 3; it[10] = 1
                    le(it).putInt(12, 482913).putInt(16, 60_000); "Ana".encodeToByteArray().copyInto(it, 20)
                }
            is CompanionDirectCommand.Begin -> { begun = true; result(8, CompanionDirectOperation.BEGIN) }
            is CompanionDirectCommand.PollReceived -> if (!texts) result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
                else "again".encodeToByteArray().let { body ->
                    result(28 + body.size, CompanionDirectOperation.RECEIVED).also {
                        val id = c.after.toInt() + 1
                        le(it).putLong(12, 3L).putInt(20, id).putInt(24, id)
                        body.copyInto(it, 28)
                    }
                }
            is CompanionDirectCommand.Collected -> result(8, CompanionDirectOperation.COLLECTED)
            // Nothing yet: the pairing goes on, no position, no request card.
            else -> result(8, CompanionDirectOperation.entries.first { it.wire == payload[5].toInt() }, CompanionDirectStatus.BUSY)
        }
        fun group(payload: ByteArray): ByteArray = when (val op = payload[5].toInt()) {
            wire.DISCOVER -> wire.message(wire.DISCOVER)
            wire.READ_ROSTER -> if (payload[8].toInt() != 0) wire.message(wire.READ_ROSTER, wire.MISSING)
                else wire.rosterResult(0, le(payload).getShort(10).toInt())
            else -> wire.message(op, wire.MISSING)
        }
        val asked = mutableListOf<Pair<Long, String>>()
        var served: UInt? = null
        while (since() < seconds * 1_000L) {
            val frame = f.last()
            if (served == frame.exchangeId) { f.scheduler.advanceBy(200); continue }
            served = frame.exchangeId
            val name = when (frame.kind) {
                0x0c -> checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload)).javaClass.simpleName
                0x0b -> "group ${frame.payload[5]}"
                1 -> "status"
                else -> error("unexpected request kind ${frame.kind}")
            }
            asked += since() to name
            val writes = f.gatt.commands.size
            f.scheduler.advanceBy(if (frame.kind == 0x0b) 600L else 200L)
            assertEquals(writes, f.gatt.commands.size, "one request at a time")
            when (frame.kind) {
                0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload)), frame.payload))
                0x0b -> f.respond(0x8f, group(frame.payload))
                else -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
            }
        }
        observation.close()
        owner.close()
        return asked
    }

    @Test
    fun aChatRestartIsBegunBeforeAndDuringTheGroupReadsAfterAReconnect() {
        // I-511 (2026-12-25 bench): B's phone connected, read the groups for 14 s, then the rest, and began its half
        // of the chat restart 25 s after the other side. The request can be there at once or come while the groups
        // are read.
        for (restartAt in listOf(0L) + (1_000L..16_000L step 500L)) {
            val asked = afterReconnect(restartAt, texts = false)
            val begin = asked.firstOrNull { it.second == "Begin" }?.first ?: error("no Begin for $restartAt: $asked")
            assertTrue(begin - restartAt <= 5_000L, "asked at $restartAt, begun at $begin")
            if (restartAt == 0L) assertTrue(begin < asked.first { it.second.startsWith("group") }.first, "before the groups: $asked")
            // The groups are read all the same: the last place, then their texts.
            assertTrue(asked.count { it.second == "group 4" } >= 4, "$asked")
            val texts = asked.firstOrNull { it.second == "group 11" }?.first ?: error("no group texts: $asked")
            assertTrue(texts <= 25_000L, "restart at $restartAt: group texts first at $texts")
        }
    }

    @Test
    fun theChatsTextsAreReadBeforeTheGroupsWhichStillGetTheirTurn() {
        for (texts in listOf(false, true)) {
            val asked = afterReconnect(restartAt = null, texts = texts)
            val group = asked.first { it.second.startsWith("group") }.first
            assertTrue(asked.first { it.second == "PollReceived" }.first < group, "texts first: $asked")
            assertTrue(group <= DIRECT_OPENING_MILLIS + 1_000L, "groups first read at $group")
            val groupTexts = asked.firstOrNull { it.second == "group 11" }?.first ?: error("no group texts: $asked")
            assertTrue(groupTexts <= 25_000L, "group texts first at $groupTexts")
        }
    }

    @Test
    fun endChatTappedWhileTheBoardStatusIsReadGoesOnceTheReadEnds() {
        // I-332 (found with I-330): End chat, Block, Accept and the other chat actions tapped while the phone read
        // the board's status (about 3 s every half minute) were turned away by the runtime with no word.
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        var holdStatus = false
        var ended = false
        val asked = mutableListOf<CompanionDirectCommand>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun board(c: CompanionDirectCommand): ByteArray {
            asked += c
            return when (c) {
                is CompanionDirectCommand.Read -> if (c.slot != 0 || ended) BleDirectSessionTest.readEmpty(c.slot)
                    else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                        it[9] = CompanionDirectState.READY.wire.toByte()
                        java.nio.ByteBuffer.wrap(it).order(java.nio.ByteOrder.LITTLE_ENDIAN).putLong(12, 3L)
                        peer.copyInto(it, 20); scope.copyInto(it, 52)
                    }
                is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
                is CompanionDirectCommand.End -> {
                    ended = true
                    result(8, if (c.keepLocation) CompanionDirectOperation.END_CHAT else CompanionDirectOperation.END)
                }
                is CompanionDirectCommand.PollReceived -> result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
                is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
                else -> error("unexpected $c")
            }
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    1 -> if (!holdStatus) f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        serve()
        runFor(5_000)
        assertEquals(binding, owner.state.directChat.chats.single().conversation.binding)

        // The board's status is being read: the shared lane is held.
        holdStatus = true
        repeat(40) { if (f.last().kind != 1) runFor(1_000) }
        assertEquals(1, f.last().kind, "the status read holds the shared lane")
        assertTrue(owner.submitDirectAction(V1DirectAction.End(binding)), "kept to go next, not turned away")
        assertTrue(asked.none { it is CompanionDirectCommand.End })
        assertTrue(owner.state.directChat.busy)
        // A second action while that one waits says why.
        assertFalse(owner.submitDirectAction(V1DirectAction.Block(binding)))
        assertEquals(V1DirectSendGuard.REQUEST_OUT.notice, owner.state.directChat.noticeFor(binding))
        // The read ends: End goes at once, and the chat is gone after the next read.
        holdStatus = false
        f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
        serve()
        // I-538: this device keeps the location link.
        assertEquals(CompanionDirectCommand.End(binding, keepLocation = true), asked.last { it !is CompanionDirectCommand.Read && it !is CompanionDirectCommand.ReadBlocked && it !is CompanionDirectCommand.PollReceived && it !is CompanionDirectCommand.PollLocation })
        runFor(10_000)
        assertTrue(owner.state.directChat.chats.isEmpty())
        assertTrue(asked.none { it is CompanionDirectCommand.Block })
        observation.close()
        owner.close()
    }

    @Test
    fun aStopThatWaitedIsSentByTheServiceToTheChatStartedAgainWithThatDevice() {
        // I-380 review: Stop sharing tapped while the chat was not listed (its device restarting), then the page was
        // left. Meanwhile the chat was started again with the same device, which carried the sharing choice to it
        // (#519). The service sends the waiting Stop to that chat's new scope as soon as the device lists it, with no
        // screen open, and lets it go once the device answered.
        V1PendingStops.reset()
        val before = CompanionDirectBinding(ByteArray(32) { (it + 1).toByte() }, ByteArray(32) { (it + 0x11).toByte() })
        V1PendingStops.addChat(before)
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        val scopeId = java.nio.ByteBuffer.wrap(scope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        var sharing = true
        // What the phone asked about location: operation, scope ID, generation.
        val asked = mutableListOf<Triple<Int, Long, Long>>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            // The device lists the chat, accepted but not Ready: no live keys (generation 0).
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.ACCEPTED.wire.toByte()
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            else -> error("unexpected $c")
        }
        fun location(payload: ByteArray): ByteArray {
            val request = java.nio.ByteBuffer.wrap(payload)
            val operation = payload[1].toInt()
            val id = request.getLong(4)
            val generation = request.getLong(12)
            asked += Triple(operation, id, generation)
            if (operation == CompanionLocationOperation.SHARE_OFF.wire) sharing = false
            val flags = if (sharing) CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX else 0
            return java.nio.ByteBuffer.allocate(28).put(2).put(operation.toByte()).put(1).put(flags.toByte())
                .putLong(id).putLong(generation).putLong(0).array()
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    CompanionLocationCodec.REQUEST_KIND -> f.respond(CompanionLocationCodec.RESPONSE_KIND, location(frame.payload))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        serve()
        runFor(5_000)
        val chat = owner.state.directChat.chats.single().conversation
        assertEquals(binding, chat.binding)
        assertFalse(chat.composerEnabled, "the chat is not Ready")

        assertTrue(Triple(CompanionLocationOperation.SHARE_OFF.wire, scopeId, 0L) in asked, "the Stop went to the new chat")
        assertFalse(sharing)
        assertFalse(V1PendingStops.waitingFor(binding), "the device answered: let go")
        runFor(3_000)
        assertEquals(1, asked.count { it.first == CompanionLocationOperation.SHARE_OFF.wire })
        observation.close()
        owner.close()
    }

    @Test
    fun aStopTappedWhileThePhonesOwnBoardRestartsIsKeptAndGoesOnceItIsBack() {
        // I-380 (2026-12-18 bench, app main 509c3001): the S24 shared in the camp a chat from its own GPS (the board
        // had no fix). Its own board B was reset; Stop sharing was tapped on Chat options 6 s later, the screen left
        // at 12 s. No "Not stopped yet", and two minutes later the device still shared. The page, the link drop, the
        // tap mid-reconnect and the service's send afterwards, as on the bench. Earlier that day the chat with camp a
        // had been ended and started again (#530 check), so the device still listed the old chat with the same device
        // (ending, not sharing) in a lower slot: the waiting Stop went there, the device answered OK (nothing to turn
        // off, no write) and the Stop was let go while the new chat kept sharing.
        V1PendingStops.reset()
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        V1PendingStops.elapsedMillis = { f.scheduler.nowMillis }
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        val oldScope = ByteArray(32) { (it + 0x21).toByte() }
        val oldScopeId = java.nio.ByteBuffer.wrap(oldScope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        val scopeId = java.nio.ByteBuffer.wrap(scope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        var ready = true
        var sharing = true
        var justBooted = false
        val offs = mutableListOf<Int>()  // each Share off's answer for the sharing chat, as the device gave it
        var offsOld = 0
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            // Slot 0: the old chat with the same device, ending. Slot 1: the chat that shares.
            is CompanionDirectCommand.Read -> when (c.slot) {
                0 -> result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[8] = 0; it[9] = CompanionDirectState.ENDING.wire.toByte()
                    java.nio.ByteBuffer.wrap(it).order(java.nio.ByteOrder.LITTLE_ENDIAN).putLong(12, 0L)
                    peer.copyInto(it, 20); oldScope.copyInto(it, 52)
                }
                1 -> result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[8] = 1
                    it[9] = (if (ready) CompanionDirectState.READY else CompanionDirectState.ACCEPTED).wire.toByte()
                    java.nio.ByteBuffer.wrap(it).order(java.nio.ByteOrder.LITTLE_ENDIAN).putLong(12, if (ready) 3L else 0L)
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
                else -> BleDirectSessionTest.readEmpty(c.slot)
            }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.PollReceived -> result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            else -> error("unexpected $c")
        }
        fun location(payload: ByteArray): ByteArray {
            val request = java.nio.ByteBuffer.wrap(payload)
            val operation = payload[1].toInt()
            val id = request.getLong(4)
            val generation = request.getLong(12)
            var status = CompanionLocationStatus.OK
            if (operation == CompanionLocationOperation.SHARE_OFF.wire && id == oldScopeId) offsOld++
            else if (operation == CompanionLocationOperation.SHARE_OFF.wire) {
                assertEquals(scopeId, id)
                // Just booted, the device's name authority is not ready yet: refused once.
                if (justBooted) { status = CompanionLocationStatus.DENIED; justBooted = false } else sharing = false
                offs += status.wire
            }
            // Sharing from this phone's GPS: the board has no fix of its own.
            val flags = if (sharing && id == scopeId) CompanionLocationFlags.SHARING else 0
            return java.nio.ByteBuffer.allocate(28).put(2).put(operation.toByte()).put(status.wire.toByte()).put(flags.toByte())
                .putLong(id).putLong(generation).putLong(0).array()
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty() || connection.closed) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    CompanionLocationCodec.REQUEST_KIND -> f.respond(CompanionLocationCodec.RESPONSE_KIND, location(frame.payload))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> return
                }
            }
            error("the phone kept asking")
        }
        // Chat options is open: the page reads its sharing every second.
        val page = V1LocationShare(binding) { owner.directLocationAuthority(binding) }
        fun runFor(millis: Long, onScreen: Boolean) = repeat((millis / 1_000).toInt()) {
            f.scheduler.advanceBy(1_000); serve()
            if (onScreen) { page.refresh(); page.read() }
        }
        serve()
        runFor(6_000, onScreen = true)
        assertTrue(owner.state.directChat.chats.single { it.conversation.binding == binding }.conversation.composerEnabled)
        assertTrue(page.status.on, "sharing is on, from this phone's GPS")

        // Board B is reset: the link drops; its chat comes back accepted (keys renewing), then Ready.
        val connections = f.facade.connections.size
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        ready = false
        justBooted = true
        repeat(3) { if (f.facade.connections.size == connections) f.scheduler.runNext() }
        page.read()
        // +6 s: Stop sharing tapped while the phone reconnects.
        page.shareOff()
        page.read()
        assertTrue(V1PendingStops.waitingFor(binding), "kept")
        assertTrue(page.stopWaiting)
        assertEquals(R.string.location_stop_not_yet, page.message)
        // +12 s: the screen is left. The link comes back; the device lists the chat, first accepted, then Ready.
        repeat(20) { if (f.facade.connections.size == connections) f.scheduler.runNext() }
        f.negotiate(18u)
        // On the new link the phone may ask about location before it reads the name and clock (as board B logged).
        repeat(20) {
            when (f.last().kind) {
                4 -> f.name()
                5 -> f.clock()
                else -> { served = null; serve() }
            }
        }
        runFor(10_000, onScreen = false)
        ready = true
        runFor(20_000, onScreen = false)
        assertTrue(offs.isNotEmpty(), "the Stop went to the chat that shares after the reconnect (old chat: $offsOld)")
        assertEquals(CompanionLocationStatus.OK.wire, offs.last(), "and the device took it: $offs")
        assertFalse(sharing)
        assertFalse(V1PendingStops.waitingFor(binding))
        V1PendingStops.elapsedMillis = { System.nanoTime() / 1_000_000L }
        observation.close()
        owner.close()
    }

    @Test
    fun aNewReadyChatWithAPersonThisPhoneSharesWithSharesAgainByItself() {
        // D-346 (I-431, with D-335): End left sharing on and the phone remembers the person. A new chat with them that
        // reaches Ready gets Share on from the service, with no screen open, once; Stop sharing forgets the person.
        V1PendingStops.reset()
        V1RememberedSharing.reset()
        V1RememberedSharing.attach(object : V1RememberedSharingStorage {
            override fun load() = emptySet<String>()
            override fun save(lines: Set<String>) = true
        })
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        V1RememberedSharing.remember(peer)
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val scopeId = java.nio.ByteBuffer.wrap(scope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        var generation = 7uL
        var ready = false
        var sharing = false
        val asked = mutableListOf<Int>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun le(bytes: ByteArray) = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = (if (ready) CompanionDirectState.READY else CompanionDirectState.ACCEPTED).wire.toByte()
                    if (ready) le(it).putLong(12, generation.toLong())
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            is CompanionDirectCommand.PollReceived -> result(8, CompanionDirectOperation.RECEIVED, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.PollLocation -> result(8, CompanionDirectOperation.LOCATION, CompanionDirectStatus.BUSY)
            is CompanionDirectCommand.Again -> result(8, CompanionDirectOperation.AGAIN, CompanionDirectStatus.STALE)
            else -> error("unexpected $c")
        }
        fun location(payload: ByteArray): ByteArray {
            val request = java.nio.ByteBuffer.wrap(payload)
            val operation = payload[1].toInt()
            val id = request.getLong(4)
            assertEquals(scopeId, id)
            asked += operation
            if (operation == CompanionLocationOperation.SHARE_ON.wire) sharing = true
            if (operation == CompanionLocationOperation.SHARE_OFF.wire) sharing = false
            val flags = if (sharing) CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX else 0
            return java.nio.ByteBuffer.allocate(28).put(2).put(operation.toByte()).put(1).put(flags.toByte())
                .putLong(id).putLong(request.getLong(12)).putLong(0).array()
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    CompanionLocationCodec.REQUEST_KIND -> f.respond(CompanionLocationCodec.RESPONSE_KIND, location(frame.payload))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        val on = { asked.count { it == CompanionLocationOperation.SHARE_ON.wire } }
        serve()
        runFor(5_000)
        assertEquals(0, on(), "not Ready yet: nothing asked")
        ready = true
        runFor(10_000)
        assertTrue(owner.state.directChat.chats.single().conversation.composerEnabled)
        assertEquals(1, on(), "Share on went by itself once the chat was Ready")
        assertTrue(sharing)
        runFor(10_000)
        assertEquals(1, on(), "once per chat")
        // 2026-12-21 bench: this phone ended the chat (sharing stays on, D-335) and the other side's text started it
        // again by itself (D-306): the same chat key, a new generation, and the device not sharing in it. The
        // remembered share goes again for the new chat.
        sharing = false
        generation = 8uL
        runFor(10_000)
        assertEquals(2, on(), "the chat started again shares again")
        assertTrue(sharing)
        runFor(10_000)
        assertEquals(2, on(), "once for that chat too")
        // Stop sharing in the chat forgets the person.
        val authority = assertNotNull(owner.directLocationAuthority(owner.state.directChat.chats.single().binding))
        assertTrue(authority.board.shareOff())
        runFor(3_000)
        assertFalse(sharing)
        assertFalse(V1RememberedSharing.shares(peer))
        V1RememberedSharing.reset()
        observation.close()
        owner.close()
    }

    @Test
    fun aStopTheDeviceRefusedWhileTheChatWasNotReadyGoesAgainOnceItIs() {
        // #526 bench (2026-12-17 night): Stop sharing tapped 6 s after board B's reset reached the device, which
        // refused it (its chat not Ready yet), and the refusal let it go: sharing stayed on. A refusal is "not now":
        // the Stop is kept and goes again until the device takes it.
        V1PendingStops.reset()
        val before = CompanionDirectBinding(ByteArray(32) { (it + 1).toByte() }, ByteArray(32) { (it + 0x11).toByte() })
        V1PendingStops.addChat(before)
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        V1PendingStops.elapsedMillis = { f.scheduler.nowMillis }
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x11).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        val scopeId = java.nio.ByteBuffer.wrap(scope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        var sharing = true
        var chatReady = false
        // What the phone asked about location: operation, scope ID, generation.
        val asked = mutableListOf<Triple<Int, Long, Long>>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            // The device lists the chat, accepted but not Ready: no live keys (generation 0).
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.ACCEPTED.wire.toByte()
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            else -> error("unexpected $c")
        }
        fun location(payload: ByteArray): ByteArray {
            val request = java.nio.ByteBuffer.wrap(payload)
            val operation = payload[1].toInt()
            val id = request.getLong(4)
            val generation = request.getLong(12)
            asked += Triple(operation, id, generation)
            val refused = operation == CompanionLocationOperation.SHARE_OFF.wire && !chatReady
            if (operation == CompanionLocationOperation.SHARE_OFF.wire && !refused) sharing = false
            val flags = if (sharing) CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX else 0
            val status = if (refused) CompanionLocationStatus.DENIED.wire else CompanionLocationStatus.OK.wire
            return java.nio.ByteBuffer.allocate(28).put(2).put(operation.toByte()).put(status.toByte()).put(flags.toByte())
                .putLong(id).putLong(generation).putLong(0).array()
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    CompanionLocationCodec.REQUEST_KIND -> f.respond(CompanionLocationCodec.RESPONSE_KIND, location(frame.payload))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        serve()
        runFor(5_000)
        val chat = owner.state.directChat.chats.single().conversation
        assertEquals(binding, chat.binding)
        assertFalse(chat.composerEnabled, "the chat is not Ready")

        val offs = { asked.count { it.first == CompanionLocationOperation.SHARE_OFF.wire } }
        assertEquals(1, offs(), "sent once")
        assertTrue(sharing, "refused: the chat is not Ready")
        assertTrue(V1PendingStops.waitingFor(binding), "a refusal is 'not now': kept")
        // The device's chat becomes Ready: the Stop goes again and is taken.
        chatReady = true
        runFor(V1PendingStops.REFUSED_WAIT_MILLIS + 2_000)
        assertTrue(offs() >= 2, "sent again")
        assertFalse(sharing)
        assertFalse(V1PendingStops.waitingFor(binding), "taken: let go")
        val taken = offs()
        runFor(10_000)
        assertEquals(taken, offs(), "nothing more once taken")
        V1PendingStops.elapsedMillis = { System.nanoTime() / 1_000_000L }
        observation.close()
        owner.close()
    }

    @Test
    fun sharingInAChatThatIsNotReadyIsStillReadAndCanBeTurnedOff() {
        // I-380: Stop sharing was offered only while the chat was Ready. While it reconnected or renewed its keys the
        // phone could neither read nor turn off the sharing its device still kept for that chat.
        val store = V1DirectChatStore()
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true, directChat = { _, _ -> }, directStore = store)
        f.name(); f.clock()
        val owner = assertNotNull(f.owner)
        val observation = checkNotNull(owner.observe {})
        val peer = ByteArray(32) { (it + 1).toByte() }
        val scope = ByteArray(32) { (it + 0x41).toByte() }
        val binding = CompanionDirectBinding(peer, scope)
        val scopeId = java.nio.ByteBuffer.wrap(scope).order(java.nio.ByteOrder.LITTLE_ENDIAN).long
        var sharing = true
        // What the phone asked about location: operation, scope ID, generation.
        val asked = mutableListOf<Triple<Int, Long, Long>>()
        fun result(size: Int, op: CompanionDirectOperation, status: CompanionDirectStatus = CompanionDirectStatus.OK) =
            ByteArray(size).also {
                "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = op.wire.toByte(); it[6] = status.wire.toByte()
            }
        fun board(c: CompanionDirectCommand): ByteArray = when (c) {
            // The device lists the chat, accepted but not Ready: no live keys (generation 0).
            is CompanionDirectCommand.Read -> if (c.slot != 0) BleDirectSessionTest.readEmpty(c.slot)
                else result(8 + 12 + 64, CompanionDirectOperation.READ).also {
                    it[9] = CompanionDirectState.ACCEPTED.wire.toByte()
                    peer.copyInto(it, 20); scope.copyInto(it, 52)
                }
            is CompanionDirectCommand.ReadBlocked -> BleDirectSessionTest.blocked(c.slot, null)
            else -> error("unexpected $c")
        }
        fun location(payload: ByteArray): ByteArray {
            val request = java.nio.ByteBuffer.wrap(payload)
            val operation = payload[1].toInt()
            val id = request.getLong(4)
            val generation = request.getLong(12)
            asked += Triple(operation, id, generation)
            if (operation == CompanionLocationOperation.SHARE_OFF.wire) sharing = false
            val flags = if (sharing) CompanionLocationFlags.SHARING or CompanionLocationFlags.BOARD_FIX else 0
            return java.nio.ByteBuffer.allocate(28).put(2).put(operation.toByte()).put(1).put(flags.toByte())
                .putLong(id).putLong(generation).putLong(0).array()
        }
        var served: Pair<Any, UInt>? = null
        fun serve() {
            repeat(200) {
                val connection = f.facade.connections.last()
                if (connection.commands.isEmpty()) return
                val frame = f.last()
                if (served == (connection to frame.exchangeId)) return
                served = connection to frame.exchangeId
                when (frame.kind) {
                    0x0c -> f.respond(0x90, board(checkNotNull(CompanionDirectConfigurationCodec.decodeCommand(frame.payload))))
                    CompanionLocationCodec.REQUEST_KIND -> f.respond(CompanionLocationCodec.RESPONSE_KIND, location(frame.payload))
                    1 -> f.readySession().snapshot.let { f.statusReply(it.copy(revision = it.revision + 1)) }
                    else -> error("unexpected request kind ${frame.kind}")
                }
            }
            error("the phone kept asking")
        }
        fun runFor(millis: Long) = repeat((millis / 1_000).toInt()) { f.scheduler.advanceBy(1_000); serve() }
        serve()
        runFor(5_000)
        val chat = owner.state.directChat.chats.single().conversation
        assertEquals(binding, chat.binding)
        assertFalse(chat.composerEnabled, "the chat is not Ready")

        val authority = assertNotNull(owner.directLocationAuthority(binding), "a listed chat's sharing can be reached")
        assertNull(authority.binding, "by its ID alone: there is no exact Ready scope")
        authority.board.refresh()
        runFor(3_000)
        assertTrue(Triple(CompanionLocationOperation.STATE.wire, scopeId, 0L) in asked, "State names the chat by its ID")
        assertTrue(authority.board.status().on, "the device still shares in this chat")

        // Turning sharing on, or asking for a position, needs the Ready chat: nothing is asked.
        val answers = mutableListOf<CompanionLocationStatus?>()
        authority.board.shareOn { answers += it }
        authority.board.request { answers += it }
        runFor(3_000)
        assertEquals(listOf<CompanionLocationStatus?>(null, null), answers)
        assertTrue(asked.none { it.first == CompanionLocationOperation.SHARE_ON.wire || it.first == CompanionLocationOperation.REQUEST.wire })
        assertTrue(sharing)

        // Stop sharing goes, by the chat's ID.
        authority.board.shareOff()
        runFor(3_000)
        assertTrue(Triple(CompanionLocationOperation.SHARE_OFF.wire, scopeId, 0L) in asked)
        assertFalse(sharing)
        authority.board.refresh()
        runFor(3_000)
        assertFalse(authority.board.status().on)
        observation.close()
        owner.close()
    }

    @Test
    fun directChatStaysOffUntilTheServiceTurnsItOn() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        assertTrue(f.gatt.commands.none { f.codec.decodeFrame(it, 5)?.kind == 0x0c })
        assertFalse(owner.submitDirectAction(V1DirectAction.StartChat))
        assertEquals(false, owner.state.directChat.available)
        owner.close()
    }

    @Test
    fun groupChatStaysOffUntilTheServiceTurnsItOn() {
        val f = ConfigurationFixture(profile = 5, withSessionOwner = true)
        f.name()
        f.clock()
        val writes = f.gatt.commands.size
        f.scheduler.advanceBy(GROUP_CHAT_POLL_MILLIS * 3)
        assertEquals(writes, f.gatt.commands.size)
        val owner = assertNotNull(f.owner)
        assertFalse(owner.submitGroupText(GroupRosterResponseFixture.GROUP_ID, "Hi"))
        owner.close()
    }

    private val groupFrameCodec = io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec

    private fun readAfter(payload: ByteArray) =
        java.nio.ByteBuffer.wrap(payload, 8, 4).order(java.nio.ByteOrder.LITTLE_ENDIAN).int

    private fun groupText(boot: Int, serial: Int, group: ULong, text: String): ByteArray {
        val bytes = text.encodeToByteArray()
        return java.nio.ByteBuffer.allocate(39 + bytes.size).order(java.nio.ByteOrder.LITTLE_ENDIAN)
            .put(byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, 11, 0, 0)).putInt(boot).putInt(serial).putLong(group.toLong())
            .put(ByteArray(8) { (it + 1).toByte() }).putInt(serial + 10).put(0).put(0).put(bytes.size.toByte()).put(bytes)
            .array()
    }

    @Test
    fun protectedProfileFiveGroupRosterDoesNotSendOnALegacyProtectedProfile() {
        val f = ConfigurationFixture(profile = 3, withSessionOwner = true)
        f.name()
        f.clock()
        val owner = assertNotNull(f.owner)
        val commands = f.gatt.commands.size
        assertFalse(owner.state.groupRoster.supported)
        assertFalse(owner.submitBoardGroupAction(V1BoardGroupAction.Refresh))
        assertEquals(commands, f.gatt.commands.size)
        owner.close()
    }
    private class ConfigurationFixture(val firstSetup: Boolean = false, val profile: Int = 3,
        optIn: Boolean = false, withController: Boolean = false, withSessionOwner: Boolean = false,
        packetOptIn: Boolean = false, packetAdmission: Boolean = true, private val firstId:Long=1,
        wireAuthority: Boolean = false, wireResponse: (ByteArray) -> ByteArray = { it },
        pairingResults: Boolean = false, outboxStorage: V1TextOutboxStorage? = null,
        private val benchTextRecord: ByteArray? = null, parameterSupport: Boolean = false,
        onParameters: (io.github.nbjelanovic.otprotocol.CompanionDeviceParameters) -> Unit = {},
        onReceived: (V1ReceivedTextEntry) -> Unit = {},
        groupChat: ((V1GroupChatMessage) -> Unit)? = null,
        directChat: ((V1DirectChatEntry, V1DirectMessage) -> Unit)? = null,
        directStore: V1DirectChatStore = V1DirectChatStore(),
        groupStore: V1GroupChatStore = V1GroupChatStore(),
        phoneSource: V1PhoneFixSource? = null, onPhoneGpsWanted: (Boolean) -> Unit = {},
        private val answerCompatibility: Boolean = true,
        groupAdministratorKnown: (ULong) -> Boolean = { true },
        serverStore: V1ServerChatStore? = null,
        nearbyStore: V1GroupNearbyStore = V1GroupNearbyStore { 0L },
        groupNames: V1GroupNameStore? = null,
        appSide: io.github.nbjelanovic.otprotocol.CompanionCompatibilitySide = V1ServerDirect.appSide,
        watchBluetooth: Boolean = false) {
        val facade=TestBluetoothFacade(returningOwnerScanSupported=true,enforceOperationGate=true)
            .also { it.watchBluetooth = watchBluetooth }
        val scheduler=TestRuntimeScheduler()
        var now=100L
        var proofTransform: (BlePacketAuthority)->BlePacketAuthority? = { it }
        var proofHook: (() -> Unit)? = null
        var proofCalls=0
        var clockHook: (() -> Unit)? = null
        var nonce=17u
        val authorityOwner = Any()
        private val elapsedMillis = { now + if (outboxStorage == null) 0L else scheduler.nowMillis }
        val wireAdapter = BlePacketAuthorityAdapter(authorityOwner, elapsedMillis)
        val runtime=BleCompanionRuntime(facade,scheduler,firstRequestId=firstId,evaluationConfirmationEnabled=optIn,confirmationClockMillis={clockHook?.invoke();elapsedMillis()},
            deviceParameterObserver=onParameters,
            packetV1Enabled=packetOptIn,packetAuthority=if (wireAuthority) wireAdapter else BlePacketAuthorityProvider { query ->
                proofCalls++;proofHook?.invoke()
                if(!packetAdmission) null else proofTransform(BlePacketAuthority(query.lease,query.callbackGeneration,
                    query.nonce,query.peer,21u,22u,99u,100000L))
            }, benchTextRecord=benchTextRecord, directChatStore=directStore, groupChatStore=groupStore,
            groupAdministratorKnown=groupAdministratorKnown, serverChatStore=serverStore, groupNearbyStore=nearbyStore, appSide=appSide,
            groupMembersRead={ id, members -> groupNames?.keepMembers(id, members) },
            groupMembersKnown={ id -> groupNames?.members(id).orEmpty() },
            groupNameRead={ id, name -> groupNames?.keepName(id, name) }).also { runtime -> outboxStorage?.let { runtime.attachTextOutbox(it, onReceived) }
                groupChat?.let { runtime.attachGroupChat(it) }
                directChat?.let { runtime.attachDirectChat(it) }
                phoneSource?.let { runtime.attachPhoneLocation(it, onPhoneGpsWanted) } }
        val controller=if(withController || withSessionOwner) TrailAppController(CompanionAppController(FakeCompanionTransport()),runtime,
            NearbyDevicesPermissionReader { NearbyDevicesPermissionState.GRANTED },RuntimeDeviceAuthorizationClaimClient(runtime),scheduler,
            groupConfirmationAdapter=RuntimeV1GroupConfirmationAdapter(runtime),groupConfirmationClock={now}) else null
        val owner = if (withSessionOwner) ConnectedDeviceSessionOwner(1, checkNotNull(controller)) else null
        val gatt: TestGattLease
        val codec=io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec
        init {
            if (owner == null) {
                controller?.chooseBluetoothDeviceMode()
                runtime.onLifecycleStart()
            }
            if(firstSetup) {
                runtime.requestScan()
                val match=CANDIDATE.copy(publicLabel="Trail-23ABCD")
                facade.scans.last().emit(BleScanEvent.Candidate(match))
                runtime.beginAuthorization(match.endpointToken)
                checkNotNull(runtime.createAuthorizationClaim(match.endpointToken,
                    DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE) {}).start()
            } else {
                facade.returningOwnerScans.single().emit(BleScanEvent.Candidate(CANDIDATE.copy(publicLabel="Trail-23ABCD")))
                facade.returningOwnerScans.single().emit(BleScanEvent.Complete)
            }
            gatt=facade.connections.single()
            gatt.pairingResultSupported = pairingResults
            gatt.deviceParametersSupported = parameterSupport
            if (wireAuthority) {
                // Explicit fixture protected exchange, completed before protocol6 negotiation queries it.
                // Android callback generation comes from this actual host graph; wire device/session generation3 is a separate domain.
                // This is the runtime callback domain, not the OTY0 device/session generation.
                val callbackGeneration = runtime.javaClass.getDeclaredField("generation").also { it.isAccessible = true }.getLong(runtime)
                val query = BlePacketAuthorityQuery(gatt, callbackGeneration, 17u, CANDIDATE.endpointToken)
                assertNotNull(wireAdapter.begin(authorityOwner, query, ByteArray(32) { (it+1).toByte() },
                    ByteArray(32) { (it+33).toByte() }, 1uL, 2u, 4uL, 0x05060708u))
                val frozen = "4f54433000068b000403020108070605000174004f545930010103000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f400100000000000000020000000300000000000000030000000000000004000000000000000403020130750000"
                    .chunked(2).map { it.toInt(16).toByte() }.toByteArray()
                for (offset in listOf(8,128)) repeat(4) { frozen[offset+it] = if(it==0) 17 else 0 }
                val codec = io.github.nbjelanovic.otprotocol.CompanionAuthorityCodec
                val response = codec.encodeResponse(checkNotNull(codec.decodeResponse(frozen)))
                wireAdapter.complete(authorityOwner, gatt, callbackGeneration, wireResponse(response))
            }
            negotiate(17u)
        }
        fun negotiate(nextNonce:UInt) {
            val gatt=facade.connections.last()
            nonce=nextNonce
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(nonce.toLong())))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
            gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
            gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(nonce.toLong(),firstId)))
            gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(nonce.toLong(),firstId)))
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(checkNotNull(codec.encodeInfo(
                io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo(if(profile==127)0xdf else 0xff,minorVersion=profile),allowProfile06=profile==6))))
            if (runtime.state is BleRuntimeState.Negotiating && (profile != 6 || benchTextRecord == null)) {
                respondToInitialSnapshot()
            }
            // D-352: on profile 5 the version check goes first; this device is V1 (step 1, every feature).
            if (answerCompatibility && profile == io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.PROFILE &&
                runtime.state is BleRuntimeState.Ready) compatible()
        }

        /** D-352: answers the version check the app sent first on a profile 5 link. */
        fun compatible(reply: io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply =
            io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply(
                io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus.OK, 1, 1,
                // A normal device: groups nearby are in no normal build (D-398).
                io.github.nbjelanovic.otprotocol.CompanionFeature.ALL and
                    io.github.nbjelanovic.otprotocol.CompanionFeature.GROUPS_NEARBY.mask.inv())) {
            assertEquals(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.REQUEST_KIND, last().kind)
            respond(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.RESPONSE_KIND,
                checkNotNull(io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.encodeReply(reply)))
        }

        fun completeBenchAuthority(quickStatus: Boolean = false, mutate: (ByteArray) -> Unit = {}) {
            val lease = facade.connections.last()
            val wire = lease.commands.last()
            val normalized = if (quickStatus) {
                wire.copyOf().also { "OTY0".encodeToByteArray().copyInto(it, 20) }
            } else wire
            val request = checkNotNull(CompanionAuthorityCodec.decodeRequest(normalized))
            val response = "4f54433000068b000403020108070605000174004f545930010103000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f400100000000000000020000000300000000000000030000000000000004000000000000000403020130750000"
                .chunked(2).map { it.toInt(16).toByte() }.toByteArray()
            java.nio.ByteBuffer.wrap(response).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
                putInt(8, request.nonce.toInt())
                putInt(12, request.exchange.toInt())
                putInt(128, request.nonce.toInt())
            }
            if (quickStatus) "OTQY".encodeToByteArray().copyInto(response, 20)
            mutate(response)
            lease.emit(BleGattEvent.StreamIndication(response))
            if (runtime.state is BleRuntimeState.Negotiating) {
                val snapshot = last()
                assertEquals(1, snapshot.kind)
                assertEquals(request.exchange + 1u, snapshot.exchangeId)
                respondToInitialSnapshot()
            }
        }

        private fun respondToInitialSnapshot() {
            val request = last()
            val payload = checkNotNull(CompanionProtocolCodec.decodeFragment(snapshotEnvelope(nonce.toLong(), 1)).value).payload
            respond(0x81, payload, request.exchangeId)
        }

        fun last()=checkNotNull(codec.decodeFrame(facade.connections.last().commands.last(),profile,allowProfile06=profile==6))
        fun respond(kind:Int,payload:ByteArray,id:UInt=last().exchangeId,stale:Boolean=false) {
            val lease = facade.connections.last()
            val event = BleGattEvent.StreamIndication(checkNotNull(codec.encodeFrame(
                io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame(kind,nonce,id,payload,profile),allowProfile06=profile==6)))
            if (stale) {
                check(lease.closed)
                lease.emitStale(event)
            } else lease.emit(event)
        }
        fun name(value:String="Trail test") {
            assertEquals(4,last().kind)
            respond(0x86,checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
                io.github.nbjelanovic.otprotocol.CompanionNamePayload(
                    io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT,if(value.isEmpty()) 0u else 1u,value))))
        }
        fun clock() {
            assertEquals(5,last().kind)
            respond(0x87,checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(2,challenge=12u))))
            val sample=checkNotNull(codec.decodeTime(last().payload))
            assertEquals(facade.civilTime.first,sample.localSecond)
            assertEquals(facade.civilTime.second,sample.format)
            respond(0x87,checkNotNull(codec.encodeTime(io.github.nbjelanovic.otprotocol.CompanionTimePayload(4,challenge=12u))))
        }
    }

    @Test fun evaluationProfileRequiresOptInAndKeepsFactoryResetUnavailable() {
        val refused=ConfigurationFixture(profile=127)
        assertIs<BleRuntimeState.Failed>(refused.runtime.state)
        assertNull(refused.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        val old=ConfigurationFixture(optIn=true);old.name();old.clock()
        assertNull(old.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        val accepted=ConfigurationFixture(profile=127,optIn=true);accepted.name();accepted.clock()
        assertIs<BleRuntimeState.Ready>(accepted.runtime.state)
        assertFalse(accepted.runtime.submitFactoryReset())
        assertNull(accepted.facade.pendingFactoryResetReceipt)
        assertNotNull(accepted.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        assertNull(accepted.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        accepted.runtime.close();old.runtime.close();refused.runtime.close()
    }

    @Test fun evaluationOfferAndResultTraverseActualProtectedRuntimeAndServiceCoordinator() {
        val f=ConfigurationFixture(profile=127,optIn=true,withController=true);f.name();f.clock()
        val controller=checkNotNull(f.controller)
        assertTrue(controller.refreshGroupConfirmation()); assertEquals(7,f.last().kind)
        val read=f.last().exchangeId
        assertFalse(f.runtime.readDeviceName());assertFalse(f.runtime.readRadioRegion());assertFalse(f.runtime.submitAction(quickStatus()))
        f.facade.clockWatchers.single().callback()
        assertEquals(read,f.last().exchangeId)
        f.now=400
        val payload=ConfirmationTestPayloads.offer()
        f.respond(0x89,payload,read)
        val review=assertIs<V1GroupConfirmationState.Review>(assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
        assertEquals(1_100L,review.offer.deadlineMillis)
        // The queued automatic clock operation owns the same lane after the read result.
        if(f.last().kind==5)f.clock()
        assertTrue(controller.confirmGroupConfirmation(review.offer)); assertEquals(7,f.last().kind)
        val decision=f.last().exchangeId
        assertTrue(decision>read);assertFalse(f.runtime.readRadioRegion());assertFalse(f.runtime.submitAction(quickStatus()))
        f.respond(0x89,ConfirmationTestPayloads.result(payload,1),decision)
        assertEquals(V1GroupConfirmationState.DeviceResult(V1GroupConfirmationDecision.CONFIRM,V1GroupConfirmationDeviceOutcome.LOCAL_CONFIRMED),
            assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
        val count=f.gatt.commands.size
        f.respond(0x89,ConfirmationTestPayloads.result(payload,1),decision)
        assertEquals(count,f.gatt.commands.size);assertFalse(controller.confirmGroupConfirmation(review.offer))
        controller.close()
    }

    @Test fun closingEvaluationSourceCannotReleaseAnUncertainRuntimeExchange() {
        val f=ConfigurationFixture(profile=127,optIn=true);f.name();f.clock()
        val source=assertNotNull(f.runtime.createGroupConfirmationSource(V1GroupConfirmationAuthority()))
        source.pollOffer();f.respond(0x89,ConfirmationTestPayloads.offer())
        val offer=assertNotNull(source.pollOffer());assertTrue(source.submit(offer,V1GroupConfirmationDecision.CONFIRM))
        source.close();assertFalse(f.runtime.readDeviceName());assertFalse(f.runtime.submitAction(quickStatus()))
        f.scheduler.advanceBy(6_000)
        assertFalse(f.runtime.readRadioRegion());assertFalse(f.runtime.submitAction(quickStatus()))
        f.runtime.disconnect();assertFalse(f.scheduler.hasOpenTimers())
        assertFailsWith<IllegalStateException>{source.pollResult()}
    }

    @Test fun waitingAndClockFailureNotificationsDoNotReenterOrLoopTheController() {
        val f=ConfigurationFixture(profile=127,optIn=true,withController=true);f.name();f.clock()
        val controller=checkNotNull(f.controller)
        assertTrue(controller.refreshGroupConfirmation())
        val waiting=io.github.nbjelanovic.otprotocol.CompanionConfirmationCodec.read().encoded().also{it[5]=5;it[6]=5}
        val before=f.gatt.commands.size
        f.respond(0x89,waiting)
        assertEquals(before,f.gatt.commands.size)
        assertEquals(V1GroupConfirmationState.Idle,assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
        assertTrue(controller.refreshGroupConfirmation());assertEquals(before+1,f.gatt.commands.size)
        f.now=99
        f.respond(0x89,ConfirmationTestPayloads.offer())
        assertIs<V1GroupConfirmationState.Closed>(assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
        assertEquals(before+1,f.gatt.commands.size)
        assertFalse(controller.refreshGroupConfirmation())
        controller.close()
    }

    @Test fun synchronousEvaluationRepliesDeferNotificationsUntilControllerOperationsFinish() {
        listOf(false,true).forEach { rollback ->
            val f=ConfigurationFixture(profile=127,optIn=true,withController=true);f.name();f.clock()
            val controller=checkNotNull(f.controller)
            val payload=ConfirmationTestPayloads.offer()
            val before=f.gatt.commands.size
            f.gatt.onCommand = {
                val request=f.last()
                assertEquals(7,request.kind)
                if(rollback) f.now=99
                f.respond(0x89,if(request.payload[5].toInt()==1) payload else ConfirmationTestPayloads.result(payload,1),request.exchangeId)
            }
            // The exact synchronous reply wins an ambiguous subsequent platform return.
            f.gatt.writeResult=false
            if(rollback) {
                assertFalse(controller.refreshGroupConfirmation())
                val closed=assertIs<V1GroupConfirmationState.Closed>(assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
                assertFalse(closed.reason==V1GroupConfirmationCloseReason.REENTRANT)
                assertEquals(before+1,f.gatt.commands.size)
            } else {
                assertTrue(controller.refreshGroupConfirmation())
                val offered=assertIs<V1GroupConfirmationState.Review>(assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation).offer
                assertTrue(controller.confirmGroupConfirmation(offered))
                assertEquals(V1GroupConfirmationState.DeviceResult(V1GroupConfirmationDecision.CONFIRM,V1GroupConfirmationDeviceOutcome.LOCAL_CONFIRMED),
                    assertIs<TrailAppUiState.BluetoothDevice>(controller.state).groupConfirmation)
                assertEquals(before+2,f.gatt.commands.size)
            }
            assertFalse(controller.refreshGroupConfirmation())
            controller.close()
        }
    }

    @Test fun setupSuggestionIsFirstConnectionOnlyAndNeverAuthoritative() {
        val first=ConfigurationFixture(firstSetup=true)
        assertNull(assertIs<BleRuntimeState.Ready>(first.runtime.state).session.configuration.suggestedDeviceName)
        first.name("")
        val state=assertIs<BleRuntimeState.Ready>(first.runtime.state).session.configuration
        assertEquals("Trail-23ABCD",state.suggestedDeviceName);assertNull(state.deviceName)
        first.gatt.emit(BleGattEvent.Disconnected)
        assertFalse(first.runtime.state is BleRuntimeState.Ready)
        val returning=ConfigurationFixture();returning.name("")
        assertNull(assertIs<BleRuntimeState.Ready>(returning.runtime.state).session.configuration.suggestedDeviceName)
    }

    @Test fun automaticConfigurationIsBoundedAndContinuesAfterNameTimeout() {
        val f=ConfigurationFixture()
        assertEquals(4,f.last().kind)
        assertNull(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.deviceName)
        val nameExchange=f.last().exchangeId
        f.scheduler.advanceBy(6000)
        assertEquals(5,f.last().kind)
        // A late name response cannot become the active device name or displace clock work.
        f.respond(0x86,checkNotNull(io.github.nbjelanovic.otprotocol.CompanionNamePayloadCodec.encode(
            io.github.nbjelanovic.otprotocol.CompanionNamePayload(
                io.github.nbjelanovic.otprotocol.CompanionNameKind.SNAPSHOT,1u,"Late"))),nameExchange)
        assertNull(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.deviceName)
        val count=f.gatt.commands.size
        f.scheduler.advanceBy(6000)
        assertFalse(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.busy)
        f.scheduler.advanceBy(60000)
        assertEquals(count,f.gatt.commands.size)
        assertFalse(f.scheduler.hasOpenTimers())
        assertTrue(f.runtime.synchronizeDisplayTime()) // Manual recovery remains possible.
        f.clock()
    }

    @Test fun clockChangesCoalesceBehindManualWorkAndUseFreshLocalSample() {
        val f=ConfigurationFixture();f.name();f.clock()
        assertEquals("Trail test",assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.deviceName)
        assertTrue(f.runtime.readRadioRegion())
        val count=f.gatt.commands.size
        f.facade.civilTime=34567u to 1
        repeat(3) { f.facade.clockWatchers.single().callback() }
        assertEquals(count,f.gatt.commands.size)
        f.respond(0x88,checkNotNull(f.codec.encodeRegion(io.github.nbjelanovic.otprotocol.CompanionRegionPayload(0x81))))
        assertEquals(count+1,f.gatt.commands.size)
        f.clock()
        assertFalse(assertIs<BleRuntimeState.Ready>(f.runtime.state).session.configuration.busy)
        assertEquals(count+2,f.gatt.commands.size)
        assertFalse(f.scheduler.hasOpenTimers())
    }

    @Test fun clockRefreshCannotOutliveItsAuthenticatedSession() {
        val f=ConfigurationFixture();f.name();f.clock()
        assertTrue(f.runtime.readDeviceName())
        val staleExchange=f.last().exchangeId
        val oldWatcher=f.facade.clockWatchers.single()
        oldWatcher.callback() // Queued behind manual read.
        f.runtime.disconnect()
        assertTrue(oldWatcher.closed)
        val count=f.gatt.commands.size
        oldWatcher.callback()
        f.scheduler.advanceBy(60000)
        assertEquals(count,f.gatt.commands.size)
        assertFalse(f.runtime.synchronizeDisplayTime())
        assertFalse(f.scheduler.hasOpenTimers())
        assertTrue(staleExchange>0u)
    }

    private class CommitModeReceiptStorage : FactoryResetReceiptStorage {
        val values=linkedMapOf<String,Long>()
        var failAfterMemoryUpdate=false
        override fun readLong(key:String)=values[key]
        override fun writeLongs(values:Map<String,Long>,removeKeys:Set<String>):Boolean {
            removeKeys.forEach(this.values::remove);this.values.putAll(values)
            return !failAfterMemoryUpdate
        }
        override fun remove(keys:Set<String>):Boolean { keys.forEach(values::remove);return true }
    }

    @Test fun actualReceiptStoreResetCorrelationDoesNotCleanAnotherPairOrReviveOldCallbacks() {
        val storage=CommitModeReceiptStorage()
        val store=AndroidFactoryResetReceiptStore(storage,{5000L},{RESET_RECEIPT})
        val foreignStorage=CommitModeReceiptStorage()
        val foreign=AndroidFactoryResetReceiptStore(foreignStorage,{5000L},{RESET_RECEIPT+1u})
        assertEquals(RESET_RECEIPT+1u,foreign.stage());val foreignBefore=foreignStorage.values.toMap()
        val facade=TestBluetoothFacade(receiptStore=store,returningOwnerScanSupported=true).apply {
            factoryResetCleanupResult=FactoryResetLocalCleanupResult.SYSTEM_BOND_REMAINS
        }
        val f=Fixture(facade);val gatt=f.readyGatt(71)
        assertTrue(f.runtime.submitFactoryReset());val requestsAfterReset=gatt.commands.size
        gatt.emit(BleGattEvent.StreamIndication(actionResultEnvelope(71,1,CompanionActionResult(
            kind=CompanionActionKind.FACTORY_RESET,factoryResetReceipt=RESET_RECEIPT,
            disposition=CompanionActionDisposition.ADMITTED))))
        gatt.emit(BleGattEvent.Disconnected)
        val oldScan=facade.resetVerificationScans.single()
        oldScan.emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT+1u))
        assertIs<BleRuntimeState.FactoryResetNotVerified>(f.runtime.state)
        assertEquals(RESET_RECEIPT,store.load());assertEquals(foreignBefore,foreignStorage.values)
        assertTrue(f.runtime.retryFactoryResetVerification())
        facade.resetVerificationScans.last().emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT))
        val complete=assertIs<BleRuntimeState.FactoryResetComplete>(f.runtime.state)
        assertTrue(complete.systemBondRemovalRequired)
        assertTrue(store.requiresFreshSetup());assertNull(store.load())
        assertEquals(foreignBefore,foreignStorage.values);assertEquals(listOf(RESET_RECEIPT),facade.factoryResetCleanupReceipts)
        oldScan.emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT+1u))
        gatt.emitStale(BleGattEvent.StreamIndication(snapshotEnvelope(71,99)))
        assertSame(complete,f.runtime.state)
        assertTrue(requestFreshSetupAfterReset(complete,{f.runtime.state},{f.runtime.requestScan()}))
        assertIs<BleRuntimeState.Scanning>(f.runtime.state)
        assertEquals(requestsAfterReset,gatt.commands.size) // Fresh scan sends no commands and starts no connection.
        assertTrue(facade.scans.last().started)
        f.runtime.close()
        val restartedFacade=TestBluetoothFacade(receiptStore=store,returningOwnerScanSupported=true)
        val restarted=BleCompanionRuntime(restartedFacade,TestRuntimeScheduler());restarted.onLifecycleStart()
        assertIs<BleRuntimeState.Idle>(restarted.state)
        assertTrue(restartedFacade.returningOwnerScans.isEmpty());assertTrue(restartedFacade.connections.isEmpty())
        restarted.close()
    }

    @Test fun failedReceiptCompletionAfterMemoryUpdateStaysUnverifiedAcrossRuntimeRecovery() {
        val storage=CommitModeReceiptStorage();val store=AndroidFactoryResetReceiptStore(storage,{5000L},{RESET_RECEIPT})
        assertEquals(RESET_RECEIPT,store.stage())
        val facade=TestBluetoothFacade(receiptStore=store,returningOwnerScanSupported=true)
        val runtime=BleCompanionRuntime(facade,TestRuntimeScheduler());runtime.onLifecycleStart()
        assertIs<BleRuntimeState.FactoryResetVerifying>(runtime.state)
        storage.failAfterMemoryUpdate=true
        facade.resetVerificationScans.single().emit(BleScanEvent.FactoryResetReceiptObserved(RESET_RECEIPT))
        val held=assertIs<BleRuntimeState.FactoryResetNotVerified>(runtime.state)
        assertEquals(FactoryResetNotVerifiedReason.LOCAL_RECORD_CLEAR_FAILED,held.reason)
        assertNull(store.load());assertTrue(store.requiresFreshSetup())
        assertTrue(facade.connections.isEmpty());assertTrue(facade.returningOwnerScans.isEmpty())
        runtime.close()
        val freshFacade=TestBluetoothFacade(receiptStore=store,returningOwnerScanSupported=true)
        val recovered=BleCompanionRuntime(freshFacade,TestRuntimeScheduler());recovered.onLifecycleStart()
        assertIs<BleRuntimeState.Idle>(recovered.state)
        assertTrue(freshFacade.returningOwnerScans.isEmpty());assertTrue(freshFacade.connections.isEmpty())
        recovered.close()
    }

    @Test fun automaticReconnectPhonePreflightBlockPreservesReasonAndReturningOwnerRecovery() {
        val blockers=listOf(BleRuntimeBlock.BLUETOOTH_DISABLED,BleRuntimeBlock.BLUETOOTH_STATE_READ_DENIED,
            BleRuntimeBlock.SCAN_PERMISSION_MISSING,BleRuntimeBlock.CONNECT_PERMISSION_MISSING,
            BleRuntimeBlock.BLUETOOTH_UNAVAILABLE,BleRuntimeBlock.PLATFORM_UNSUPPORTED)
        for (blocker in blockers) {
            val scheduler=TestRuntimeScheduler()
            val facade=TestBluetoothFacade(returningOwnerScanSupported=true)
            val fixture=Fixture(facade=facade,scheduler=scheduler)
            val first=fixture.readyGatt(71)
            val scans=facade.scans.size;val returning=facade.returningOwnerScans.size
            val commands=first.commands.size
            first.emit(BleGattEvent.Disconnected)
            assertEquals(1,assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state).attempt)
            facade.preflight=BlePreflight(blocker)
            scheduler.advanceBy(999)
            assertIs<BleRuntimeState.Reconnecting>(fixture.runtime.state)
            scheduler.advanceBy(1)
            assertEquals(blocker,assertIs<BleRuntimeState.Blocked>(fixture.runtime.state).reason)
            assertEquals(1,facade.connections.size);assertEquals(commands,first.commands.size)
            assertTrue(first.closed);assertFalse(scheduler.hasOpenTimers())
            first.emitStale(BleGattEvent.ProfileReady)
            first.emitStale(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(71)))
            assertEquals(blocker,assertIs<BleRuntimeState.Blocked>(fixture.runtime.state).reason)
            fixture.runtime.retryDiscovery()
            assertEquals(returning,facade.returningOwnerScans.size)
            assertEquals(scans,facade.scans.size)
            facade.preflight=BlePreflight()
            fixture.runtime.retryDiscovery()
            assertIs<BleRuntimeState.FindingReturningOwner>(fixture.runtime.state)
            assertEquals(returning+1,facade.returningOwnerScans.size)
            assertEquals(scans,facade.scans.size)
            facade.returningOwnerScans.last().apply {
                emit(BleScanEvent.Candidate(CANDIDATE));emit(BleScanEvent.Complete)
            }
            val fresh=facade.connections.last()
            assertIs<BleRuntimeState.Connecting>(fixture.runtime.state)
            fixture.advanceReturningOwnerToInitialSnapshot(fresh,72)
            assertFalse(fixture.runtime.state is BleRuntimeState.Ready)
            fresh.emit(BleGattEvent.StreamIndication(snapshotEnvelope(72,1)))
            assertEquals(72L,assertIs<BleRuntimeState.Ready>(fixture.runtime.state).session.sessionNonce)
            fixture.runtime.retryDiscovery()
            assertEquals(returning+1,facade.returningOwnerScans.size)
            fixture.runtime.close()
        }
    }

    @Test fun manualAuthorizationPreflightBlockStillFailsClosedWithoutTransportOrRetry() {
        val fixture=Fixture();fixture.startScanWithCandidate()
        assertEquals(CANDIDATE,fixture.runtime.beginAuthorization(CANDIDATE.endpointToken))
        val events=mutableListOf<DeviceAuthorizationClaimEvent>()
        val claim=checkNotNull(fixture.runtime.createAuthorizationClaim(CANDIDATE.endpointToken,
            DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE,events::add))
        fixture.facade.preflight=BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        assertTrue(claim.start())
        assertEquals(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE,
            assertIs<BleRuntimeState.Failed>(fixture.runtime.state).reason)
        assertIs<DeviceAuthorizationClaimEvent.Unavailable>(events.single())
        assertTrue(fixture.facade.connections.isEmpty())
        fixture.facade.preflight=BlePreflight();fixture.runtime.retryDiscovery()
        assertIs<BleRuntimeState.Failed>(fixture.runtime.state)
        assertTrue(fixture.facade.connections.isEmpty())
        fixture.runtime.close()
    }

    @Test fun stoppingBlockedAutomaticReconnectPreventsRecoveryUntilFreshLifecycleStart() {
        val scheduler=TestRuntimeScheduler();val facade=TestBluetoothFacade(returningOwnerScanSupported=true)
        val fixture=Fixture(facade=facade,scheduler=scheduler);val first=fixture.readyGatt(71)
        first.emit(BleGattEvent.Disconnected);facade.preflight=BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        scheduler.advanceBy(1000)
        assertIs<BleRuntimeState.Blocked>(fixture.runtime.state)
        val scans=facade.returningOwnerScans.size
        fixture.runtime.onLifecycleStop();facade.preflight=BlePreflight();fixture.runtime.retryDiscovery()
        assertIs<BleRuntimeState.Inactive>(fixture.runtime.state)
        assertEquals(scans,facade.returningOwnerScans.size)
        fixture.runtime.onLifecycleStart()
        assertIs<BleRuntimeState.FindingReturningOwner>(fixture.runtime.state)
        assertEquals(scans+1,facade.returningOwnerScans.size)
        fixture.runtime.close()
    }

    @Test fun bluetoothOffDuringScanClosesLeaseAndRejectsLateCandidate() {
        val f = Fixture()
        f.runtime.requestScan()
        val scan = f.facade.scans.single()
        f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        scan.emit(BleScanEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        assertTrue(scan.closed)
        assertEquals(BleRuntimeFailure.SCAN_START_FAILED, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
        scan.emit(BleScanEvent.Candidate(CANDIDATE))
        assertIs<BleRuntimeState.Failed>(f.runtime.state)
        assertTrue(f.facade.connections.isEmpty())
        f.runtime.close()
    }

    @Test fun bluetoothOffWhileConnectedReleasesSessionAndCannotReconnectOrAcceptOldEvents() {
        val scheduler = TestRuntimeScheduler()
        val f = Fixture(scheduler = scheduler)
        val gatt = f.readyGatt(71)
        f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        gatt.emit(BleGattEvent.Disconnected)
        assertTrue(gatt.closed)
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state)
        scheduler.advanceBy(1_000)
        assertEquals(BleRuntimeState.Blocked(BleRuntimeBlock.BLUETOOTH_DISABLED), f.runtime.state)
        assertEquals(1, f.facade.connections.size)
        gatt.emitStale(BleGattEvent.ProfileReady)
        assertIs<BleRuntimeState.Blocked>(f.runtime.state)
        assertFalse(scheduler.hasOpenTimers())
        f.runtime.close()
    }

    @Test fun automaticRecoveryOfBlockedSetupWaitsForFreshPermissionAndExplicitScan() {
        val f = Fixture()
        f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        f.runtime.requestScan()

        f.facade.preflight = BlePreflight(BleRuntimeBlock.SCAN_PERMISSION_MISSING)
        f.runtime.refreshBluetoothPreflight()
        assertEquals(BleRuntimeState.Blocked(BleRuntimeBlock.SCAN_PERMISSION_MISSING), f.runtime.state)
        assertTrue(f.facade.scans.isEmpty())

        f.facade.preflight = BlePreflight()
        f.runtime.refreshBluetoothPreflight()
        assertIs<BleRuntimeState.Idle>(f.runtime.state)
        assertTrue(f.facade.scans.isEmpty())
        assertTrue(f.facade.returningOwnerScans.isEmpty())
        f.runtime.requestScan()
        assertEquals(1, f.facade.scans.size)
        f.runtime.close()
    }

    @Test fun pendingFactoryResetReceiptRefusesNormalAutomaticAndManualDiscovery() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val runtime = BleCompanionRuntime(facade, TestRuntimeScheduler())
        facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        runtime.onLifecycleStart()
        facade.pendingFactoryResetReceipt = RESET_RECEIPT
        facade.preflight = BlePreflight()

        runtime.refreshBluetoothPreflight()
        assertEquals(BluetoothRecoveryRefusal.RESET_PENDING, runtime.retryDiscovery())
        assertIs<BleRuntimeState.Blocked>(runtime.state)
        assertEquals(RESET_RECEIPT, facade.pendingFactoryResetReceipt)
        assertTrue(facade.returningOwnerScans.isEmpty())
        assertTrue(facade.scans.isEmpty())
        assertTrue(facade.resetVerificationScans.isEmpty())
        runtime.close()
    }

    // Saved-board automatic retry: the owner asked that the app reconnect by itself, without a
    // force-stop, after any recoverable failure (2026-11-30). Only the bonded D0 route is used.

    @Test
    fun savedBoardNegotiationFailureRetriesByItselfAndReachesReady() {
        val f = SavedBoardFixture()
        f.failNegotiation(f.findBoard())
        assertEquals(BleRuntimeFailure.NEGOTIATION_TIMEOUT, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
        assertTrue(f.runtime.savedBoardRetryPending)
        assertEquals(5_000L, f.scheduler.nextOpen().delayMillis)

        f.scheduler.advanceBy(5_000L)
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertEquals(2, f.facade.returningOwnerScans.size)
        val gatt = f.findBoard()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, gatt.purpose)
        f.connect(gatt, sessionNonce = 23)
        assertEquals(CANDIDATE, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.companion)
        assertFalse(f.runtime.savedBoardRetryPending)
        assertTrue(f.facade.scans.isEmpty(), "a retry never enters Add Device")
    }

    @Test
    fun aRefusedWorkingConnectionReconnectsQuietlyOnceThenShowsTheError() {
        // D-309 (I-270): the board dropped a slow request and refuses the rest of this connection.
        val f = SavedBoardFixture()
        f.connect(f.findBoard(), sessionNonce = 17)
        val first = f.facade.connections.last()
        first.emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state, "no error shown")
        assertTrue(first.closed)
        f.scheduler.advanceBy(1_000L)
        assertEquals(2, f.facade.connections.size, "a new connection")
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, f.facade.connections.last().purpose)
        f.connect(f.facade.connections.last(), sessionNonce = 23)
        assertEquals(23, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.sessionNonce)

        // Refused again soon after: the error shows as before, with no quick second reconnect.
        f.nowMillis += AUTHORIZATION_RECONNECT_WINDOW_MILLIS - 1
        f.facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        val failed = assertIs<BleRuntimeState.Failed>(f.runtime.state)
        assertEquals(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE, failed.reason)
        assertEquals(BleConnectionDiagnostic.GATT_AUTHORIZATION_REJECTED, failed.connectionDiagnostic)
        // I-455: but a minute later the saved board is tried again by itself, the same bonded route as opening the app.
        assertTrue(f.runtime.savedBoardRetryPending)
        assertEquals(REFUSED_SAVED_BOARD_RETRY_MILLIS, f.scheduler.nextOpen().delayMillis)
        val scans = f.facade.returningOwnerScans.size
        f.scheduler.advanceBy(REFUSED_SAVED_BOARD_RETRY_MILLIS - 1)
        assertEquals(scans, f.facade.returningOwnerScans.size, "not before the minute")
        f.scheduler.advanceBy(1)
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertEquals(scans + 1, f.facade.returningOwnerScans.size)
    }

    @Test
    fun aSavedBoardThatRefusedAndThenRestartedReconnectsWithoutATap() {
        // I-455 (2026-12-22 bench): board B ran a build that refused a request, then restarted with the normal one.
        // The S24 showed "Couldn't ask your device to approve this phone" for about 5 minutes; Scan again worked.
        val f = SavedBoardFixture()
        f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertEquals(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
        assertTrue(f.runtime.savedBoardRetryPending)
        f.scheduler.advanceBy(REFUSED_SAVED_BOARD_RETRY_MILLIS)
        val gatt = f.findBoard()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, gatt.purpose)
        f.connect(gatt, sessionNonce = 31)
        assertEquals(31, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.sessionNonce)
        assertTrue(f.facade.scans.isEmpty(), "a retry never enters Add Device")
    }

    @Test
    fun aRefusalWhileTheNewConnectionStartsShowsTheErrorAndALaterOneReconnectsAgain() {
        // D-309 (I-270): only a working connection is reconnected, once.
        val f = SavedBoardFixture()
        f.connect(f.findBoard(), sessionNonce = 17)
        f.facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        f.scheduler.advanceBy(1_000L)
        val second = f.facade.connections.last()
        second.emit(BleGattEvent.ProfileReady)
        second.emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertEquals(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
        // No quick reconnect; I-455: the saved-board retry comes a minute later.
        assertEquals(REFUSED_SAVED_BOARD_RETRY_MILLIS, f.scheduler.nextOpen().delayMillis)

        // Long after, a working connection refused again gets its own quiet reconnect.
        val g = SavedBoardFixture()
        g.connect(g.findBoard(), sessionNonce = 17)
        g.facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        g.scheduler.advanceBy(1_000L)
        g.connect(g.facade.connections.last(), sessionNonce = 23)
        g.nowMillis += AUTHORIZATION_RECONNECT_WINDOW_MILLIS
        g.facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertIs<BleRuntimeState.Reconnecting>(g.runtime.state)
    }

    @Test
    fun aRefusedSavedBoardIsNotRetriedAfterDisconnectNorAfterADeniedClaim() {
        // I-455 limits: D-309 (4) Disconnect keeps the app disconnected, also after reopening, until Connect; the
        // minute-long retry never runs then. A Denied claim still stops every retry and waits for the person.
        val kept = KeptStayDisconnected()
        val f = SavedBoardFixture(stayDisconnected = kept)
        f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        assertTrue(f.runtime.savedBoardRetryPending)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on)
        f.assertNotRetried("disconnected while a refused board waited for its retry")
        val reopened = SavedBoardFixture(stayDisconnected = kept)
        reopened.assertNotRetried("reopened after Disconnect")

        val g = SavedBoardFixture()
        val gatt = g.findBoard()
        gatt.emit(BleGattEvent.ProfileReady)
        gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
        gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
        gatt.emit(BleGattEvent.StreamIndication(authorizationDeniedEnvelope(17)))
        g.assertNotRetried("denied")
        // A refused request after that still doesn't bring the retries back without the person.
        g.facade.connections.lastOrNull()?.emit(BleGattEvent.Failed(BleGattFailure.AUTHORIZATION_REJECTED))
        g.assertNotRetried("refused after a denial")
    }

    @Test
    fun connectAfterDisconnectLooksForTheSavedDeviceAtOnce() {
        // I-589 (D-480)
        val kept = KeptStayDisconnected()
        val f = SavedBoardFixture(stayDisconnected = kept)
        // Stopping a search is not a Disconnect from a device.
        f.runtime.disconnectAndStay()
        assertTrue(kept.on)
        assertFalse(kept.device)
        f.runtime.connectSavedBoard()
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertFalse(kept.on)
        f.connect(f.findBoard(), sessionNonce = 17)

        // While connected there is nothing to look for.
        val scans = f.facade.returningOwnerScans.size
        f.runtime.connectSavedBoard()
        assertIs<BleRuntimeState.Ready>(f.runtime.state)
        assertEquals(scans, f.facade.returningOwnerScans.size)

        f.runtime.disconnectAndStay()
        assertTrue(kept.on && kept.device)
        f.runtime.connectSavedBoard()
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertEquals(scans + 1, f.facade.returningOwnerScans.size)
        // Stopped before it was found: still the Disconnect of before.
        f.runtime.disconnectAndStay()
        assertTrue(kept.on && kept.device)

        // Connected again, then a link that is lost and given up on is not a Disconnect.
        f.runtime.connectSavedBoard()
        f.connect(f.findBoard(), sessionNonce = 19)
        assertFalse(kept.device)
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on)
        assertFalse(kept.device)
    }

    @Test
    fun aStoppedSearchForAUsedDeviceIsRememberedUntilADeviceConnects() {
        // I-593: after Stop reconnecting only a scan was offered, and a scan leaves out a paired device.
        val kept = KeptStayDisconnected()
        val f = SavedBoardFixture(stayDisconnected = kept)
        // This phone has never used a device: the scan is right.
        f.runtime.disconnectAndStay()
        assertFalse(kept.search)
        f.runtime.connectSavedBoard()
        f.connect(f.findBoard(), sessionNonce = 17)
        // A Disconnect from the device has its own card.
        f.runtime.disconnectAndStay()
        assertTrue(kept.device)
        assertFalse(kept.search)
        f.runtime.connectSavedBoard()
        f.connect(f.findBoard(), sessionNonce = 19)

        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on && kept.search)
        assertFalse(kept.device)
        f.assertNotRetried("stopped")
        // Connect finds the device again; stopping that search, or a scan for a new device, leads back here.
        f.runtime.connectSavedBoard()
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on && kept.search)
        f.runtime.requestScan()
        assertIs<BleRuntimeState.Scanning>(f.runtime.state)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on && kept.search)
        f.runtime.connectSavedBoard()
        f.connect(f.findBoard(), sessionNonce = 21)
        assertFalse(kept.on || kept.search)

        // After an app restart the phone still knows that it has used one.
        val again = KeptStayDisconnected()
        val g = SavedBoardFixture(savedRecipient = true, stayDisconnected = again)
        g.runtime.disconnectAndStay()
        assertTrue(again.on && again.search)
    }

    @Test
    fun aStoppedSearchAfterAResetIsNotForADeviceToGoBackTo() {
        // I-593: a device that was reset has to be set up anew.
        val kept = KeptStayDisconnected()
        val f = SavedBoardFixture(savedRecipient = true, stayDisconnected = kept)
        f.facade.freshSetupRequired = true
        f.runtime.disconnectAndStay()
        assertTrue(kept.on)
        assertFalse(kept.search)
    }

    @Test
    fun disconnectIsRememberedUntilThePersonAsksToConnect() {
        // D-309 (I-249)
        val kept = KeptStayDisconnected()
        val f = SavedBoardFixture(stayDisconnected = kept)
        f.connect(f.findBoard(), sessionNonce = 17)
        f.runtime.disconnectAndStay()
        assertTrue(kept.on)
        assertIs<BleRuntimeState.Idle>(f.runtime.state)
        f.assertNotRetried("disconnected")
        // The app leaves the screen and comes back.
        f.runtime.setStatusRefreshForeground(false)
        f.runtime.onLifecycleStop()
        f.runtime.onLifecycleStart()
        f.runtime.setStatusRefreshForeground(true)
        assertIs<BleRuntimeState.Idle>(f.runtime.state)
        assertEquals(1, f.facade.returningOwnerScans.size)
        f.assertNotRetried("reopened")

        // A new owner (the app reopened after it stopped, or a phone restart) reads the kept choice.
        val reopened = SavedBoardFixture(stayDisconnected = kept)
        assertIs<BleRuntimeState.Idle>(reopened.runtime.state)
        assertTrue(reopened.facade.returningOwnerScans.isEmpty())
        reopened.assertNotRetried("new owner")

        // Connect is the person asking: it is forgotten, and the next start looks for the device again.
        reopened.runtime.requestScan()
        assertFalse(kept.on)
        val later = SavedBoardFixture(stayDisconnected = kept)
        assertEquals(1, later.facade.returningOwnerScans.size)

        // A plain disconnect (the app itself letting go) is not remembered.
        later.connect(later.findBoard(), sessionNonce = 19)
        later.runtime.disconnect()
        assertFalse(kept.on)
    }

    @Test
    fun savedBoardReconnectFailureAfterLinkDropRetriesAndReconnects() {
        val f = SavedBoardFixture()
        f.connect(f.findBoard(), sessionNonce = 17)
        f.facade.connections.last().emit(BleGattEvent.Disconnected)
        assertIs<BleRuntimeState.Reconnecting>(f.runtime.state)
        f.scheduler.advanceBy(1_000L)
        val restarted = f.facade.connections.last()
        assertEquals(2, f.facade.connections.size)
        // The board is still starting: the reconnect stalls in negotiation, which used to end here.
        f.failNegotiation(restarted)
        assertEquals(BleRuntimeFailure.NEGOTIATION_TIMEOUT, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
        assertTrue(f.runtime.savedBoardRetryPending)

        f.scheduler.advanceBy(5_000L)
        f.connect(f.findBoard(), sessionNonce = 29)
        assertEquals(29, assertIs<BleRuntimeState.Ready>(f.runtime.state).session.sessionNonce)
        assertEquals(3, f.facade.connections.size)
    }

    @Test
    fun savedBoardRetryStopsInBackgroundAndTriesAtOnceBackOnScreen() {
        val f = SavedBoardFixture()
        f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        assertTrue(f.runtime.savedBoardRetryPending)
        assertTrue(f.scheduler.hasOpenTimers())

        f.runtime.setStatusRefreshForeground(false)
        assertFalse(f.scheduler.hasOpenTimers(), "no saved-board scan while no screen observes")
        f.scheduler.advanceBy(10 * 60_000L)
        assertEquals(1, f.facade.returningOwnerScans.size)
        assertIs<BleRuntimeState.Failed>(f.runtime.state)

        f.runtime.setStatusRefreshForeground(true)
        assertEquals(0L, f.scheduler.nextOpen().delayMillis)
        f.scheduler.runNext()
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertEquals(2, f.facade.returningOwnerScans.size)
        // The backoff starts afresh after the immediate attempt.
        f.boardAway()
        assertEquals(5_000L, f.scheduler.nextOpen().delayMillis)
    }

    @Test
    fun savedBoardRetryBackoffIsBoundedAndUsesOnlyTheBondedScan() {
        val f = SavedBoardFixture()
        f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        val delays = mutableListOf<Long>()
        repeat(7) {
            val timer = f.scheduler.nextOpen()
            delays += timer.delayMillis
            assertEquals(1, f.scheduler.pending.count { !it.closed && !it.ran }, "one timer at a time")
            f.scheduler.advanceBy(timer.delayMillis)
            f.boardAway()
            assertIs<BleRuntimeState.Idle>(f.runtime.state)
            assertTrue(f.runtime.savedBoardRetryPending)
        }
        assertEquals(listOf(5_000L, 10_000L, 20_000L, 30_000L, 30_000L, 30_000L, 30_000L), delays)
        assertEquals(8, f.facade.returningOwnerScans.size)
        assertTrue(f.facade.scans.isEmpty())
        assertEquals(1, f.facade.connections.size)

        f.runtime.setStatusRefreshForeground(false)
        assertFalse(f.scheduler.hasOpenTimers())
    }

    @Test
    fun savedBoardFailuresThatNeedThePersonAreNotRetried() {
        val needsPerson = listOf(
            BleGattFailure.BOND_REQUIRED,
            BleGattFailure.SECURITY_REJECTED,
            BleGattFailure.PERMISSION_REVOKED,
        )
        for (failure in needsPerson) {
            val f = SavedBoardFixture()
            f.findBoard().emit(BleGattEvent.Failed(failure))
            f.assertNotRetried("$failure")
        }
        run {
            val f = SavedBoardFixture()
            f.scan().emit(BleScanEvent.Candidate(CANDIDATE))
            f.scan().emit(BleScanEvent.Candidate(BleDiscoveredCompanion("second-authorized", "Authorized device 2")))
            assertEquals(BleRuntimeFailure.RETURNING_OWNER_AMBIGUOUS, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
            f.assertNotRetried("ambiguous")
        }
        run {
            // The board refused this phone's claim.
            val f = SavedBoardFixture()
            val gatt = f.findBoard()
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
            gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
            gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(17)))
            gatt.emit(BleGattEvent.StreamIndication(authorizationDeniedEnvelope(17)))
            assertIs<BleRuntimeState.Idle>(f.runtime.state)
            f.assertNotRetried("denied")
        }
        run {
            // Stop reconnecting is the person's choice.
            val f = SavedBoardFixture()
            f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
            assertTrue(f.runtime.savedBoardRetryPending)
            f.runtime.disconnect()
            assertIs<BleRuntimeState.Idle>(f.runtime.state)
            f.assertNotRetried("stop reconnecting")
            f.runtime.setStatusRefreshForeground(false)
            f.runtime.setStatusRefreshForeground(true)
            f.assertNotRetried("stop reconnecting after foreground")
        }
    }

    @Test
    fun firstUseAndAddDeviceFailuresAreNotRetried() {
        run {
            // No saved recipient and no saved board seen: first use stays explicit.
            val f = SavedBoardFixture()
            f.boardAway()
            assertIs<BleRuntimeState.Idle>(f.runtime.state)
            f.assertNotRetried("first use")
        }
        run {
            val f = SavedBoardFixture()
            f.boardAway()
            f.runtime.requestScan()
            f.facade.scans.single().emit(BleScanEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
            assertEquals(BleRuntimeFailure.SCAN_START_FAILED, assertIs<BleRuntimeState.Failed>(f.runtime.state).reason)
            f.assertNotRetried("add device")
            assertEquals(1, f.facade.scans.size)
        }
    }

    /** I-141 follow-up: the board was off when the app opened and is switched on later. */
    @Test
    fun savedBoardAwayFromAppOpenIsRetriedWhenARecipientIsSaved() {
        val f = SavedBoardFixture(savedRecipient = true)
        f.boardAway()
        assertIs<BleRuntimeState.Idle>(f.runtime.state)
        assertTrue(f.runtime.savedBoardRetryPending)
        f.scheduler.advanceBy(5_000L)
        assertEquals(2, f.facade.returningOwnerScans.size)
        val gatt = f.findBoard()
        assertEquals(BleConnectionPurpose.EXISTING_OWNER, gatt.purpose)
        assertTrue(f.facade.scans.isEmpty())
    }

    @Test
    fun bluetoothOnTriesTheSavedBoardAtOnce() {
        run {
            val f = SavedBoardFixture(watchBluetooth = true)
            f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
            // Bluetooth is off when the retry fires: the Blocked card and its recovery take over.
            f.facade.preflight = BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
            f.scheduler.advanceBy(5_000L)
            assertEquals(BleRuntimeBlock.BLUETOOTH_DISABLED, assertIs<BleRuntimeState.Blocked>(f.runtime.state).reason)
            assertFalse(f.scheduler.hasOpenTimers())
            f.facade.preflight = BlePreflight()
            assertNotNull(f.facade.bluetoothTurnedOn).invoke()
            assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
            assertEquals(2, f.facade.returningOwnerScans.size)
        }
        run {
            val f = SavedBoardFixture(watchBluetooth = true)
            f.findBoard().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
            f.scheduler.advanceBy(5_000L)
            f.boardAway()
            assertEquals(10_000L, f.scheduler.nextOpen().delayMillis)
            assertNotNull(f.facade.bluetoothTurnedOn).invoke()
            assertEquals(0L, f.scheduler.pending.last { !it.closed && !it.ran }.delayMillis)
            f.scheduler.runNext()
            assertEquals(3, f.facade.returningOwnerScans.size)
        }
    }

    @Test
    fun tryAgainAfterSavedBoardNegotiationFailureSearchesTheSavedBoardNotAddDevice() {
        val f = SavedBoardFixture()
        f.failNegotiation(f.findBoard())
        // The Failed card's button calls this same entry point.
        f.runtime.requestScan()
        assertIs<BleRuntimeState.FindingReturningOwner>(f.runtime.state)
        assertTrue(f.facade.scans.isEmpty())
        assertEquals(2, f.facade.returningOwnerScans.size)
    }

    @Test
    fun savedBoardRetryIsOffUnlessTheOwnerEnablesIt() {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true)
        val scheduler = TestRuntimeScheduler()
        val runtime = BleCompanionRuntime(facade, scheduler)
        runtime.onLifecycleStart()
        runtime.setStatusRefreshForeground(true)
        facade.returningOwnerScans.single().apply {
            emit(BleScanEvent.Candidate(CANDIDATE))
            emit(BleScanEvent.Complete)
        }
        facade.connections.single().emit(BleGattEvent.Failed(BleGattFailure.PLATFORM_FAILURE))
        assertFalse(runtime.savedBoardRetryPending)
        assertFalse(scheduler.hasOpenTimers())
    }

    private class SavedRecipientOutbox : V1TextOutboxStorage {
        private var snapshot = V1TextOutboxSnapshot(recipient = "cd".repeat(32))
        override fun load(): V1TextOutboxSnapshot = snapshot
        override fun save(snapshot: V1TextOutboxSnapshot): Boolean {
            this.snapshot = snapshot
            return true
        }
    }

    private class KeptStayDisconnected(var on: Boolean = false, var device: Boolean = false) : StayDisconnectedChoice {
        var search = false
        override fun stoppedSearch() = search
        override fun saveStoppedSearch(on: Boolean) { search = on }
        override fun load() = on
        override fun save(on: Boolean) { this.on = on }
        override fun fromDevice() = device
        override fun saveFromDevice(on: Boolean) { device = on }
    }

    private class SavedBoardFixture(
        savedRecipient: Boolean = false,
        watchBluetooth: Boolean = false,
        stayDisconnected: StayDisconnectedChoice = NoSavedStayDisconnected,
    ) {
        val facade = TestBluetoothFacade(returningOwnerScanSupported = true).also { it.watchBluetooth = watchBluetooth }
        val scheduler = TestRuntimeScheduler()
        var nowMillis = 1_000L
        val runtime = BleCompanionRuntime(facade, scheduler, confirmationClockMillis = { nowMillis },
            savedBoardAutoRetry = true, stayDisconnected = stayDisconnected).also { runtime ->
            if (savedRecipient) runtime.attachTextOutbox(SavedRecipientOutbox())
            runtime.onLifecycleStart()
            // An app screen observes the owner.
            runtime.setStatusRefreshForeground(true)
        }

        fun scan() = facade.returningOwnerScans.last()

        fun findBoard(): TestGattLease {
            val before = facade.connections.size
            scan().emit(BleScanEvent.Candidate(CANDIDATE))
            scan().emit(BleScanEvent.Complete)
            assertEquals(before + 1, facade.connections.size)
            return facade.connections.last()
        }

        fun boardAway() = scan().emit(BleScanEvent.Complete)

        fun failNegotiation(gatt: TestGattLease) {
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(17)))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
            assertPhase(runtime, BleNegotiationPhase.STREAM_SUBSCRIPTION)
            val deadline = scheduler.nextOpen()
            assertEquals(NEGOTIATION_STEP_TIMEOUT_MILLIS, deadline.delayMillis)
            deadline.run()
            assertTrue(gatt.closed)
        }

        fun connect(gatt: TestGattLease, sessionNonce: Long) {
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(sessionNonce)))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
            gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
            gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(sessionNonce)))
            gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(sessionNonce)))
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(protocolInfoBytes()))
            gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(sessionNonce = sessionNonce, eventId = 1)))
            assertIs<BleRuntimeState.Ready>(runtime.state)
        }

        fun assertNotRetried(case: String) {
            assertFalse(runtime.savedBoardRetryPending, case)
            val scans = facade.returningOwnerScans.size
            val connections = facade.connections.size
            scheduler.advanceBy(10 * 60_000L)
            assertEquals(scans, facade.returningOwnerScans.size, case)
            assertEquals(connections, facade.connections.size, case)
        }
    }

    private class Fixture(
        val facade: TestBluetoothFacade = TestBluetoothFacade(),
        scheduler: TestRuntimeScheduler = TestRuntimeScheduler(),
        maximumReconnectAttempts: Int = DEFAULT_MAX_RECONNECT_ATTEMPTS,
        firstRequestId: Long = 1,
    ) {
        val runtime = BleCompanionRuntime(facade, scheduler, maximumReconnectAttempts, firstRequestId)

        init {
            runtime.onLifecycleStart()
        }

        fun startScanWithCandidate() {
            runtime.requestScan()
            facade.scans.last().emit(BleScanEvent.Candidate(CANDIDATE))
        }

        fun selectAndGatt(): TestGattLease {
            assertEquals(CANDIDATE, runtime.beginAuthorization(CANDIDATE.endpointToken))
            assertTrue(runtime.authorizationAccepted(CANDIDATE.endpointToken))
            return facade.connections.last()
        }

        fun connectGatt(): TestGattLease {
            startScanWithCandidate()
            return selectAndGatt()
        }

        fun advanceToProtocolInfo(gatt: TestGattLease) {
            gatt.emit(BleGattEvent.SecurityEstablished(SECURE_LINK))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
        }

        fun advanceToInitialSnapshot(gatt: TestGattLease) {
            advanceToProtocolInfo(gatt)
            gatt.emit(BleGattEvent.ProtocolInfoRead(protocolInfoBytes()))
            gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
        }

        fun advanceReturningOwnerToInitialSnapshot(gatt: TestGattLease, sessionNonce: Long) {
            gatt.emit(BleGattEvent.ProfileReady)
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(authorizationProtocolInfoBytes(sessionNonce)))
            gatt.emit(BleGattEvent.MtuChanged(COMPANION_MINIMUM_ATT_MTU))
            gatt.emit(BleGattEvent.StreamIndicationsSubscribed)
            gatt.emit(BleGattEvent.StreamIndication(authorizationPendingEnvelope(sessionNonce)))
            gatt.emit(BleGattEvent.StreamIndication(authorizationAcceptedEnvelope(sessionNonce)))
            gatt.emit(BleGattEvent.ProtectedProtocolInfoRead(protocolInfoBytes()))
        }

        fun readyGatt(sessionNonce: Long, initialEventId: Long = 1): TestGattLease {
            val gatt = connectGatt()
            advanceToInitialSnapshot(gatt)
            gatt.emit(BleGattEvent.StreamIndication(snapshotEnvelope(sessionNonce, initialEventId)))
            assertIs<BleRuntimeState.Ready>(runtime.state)
            return gatt
        }

        fun exhaustFastRetries(scheduler: TestRuntimeScheduler) {
            readyGatt(71).emit(BleGattEvent.Disconnected)
            for (delay in listOf(1_000L, 2_000L, 4_000L)) {
                assertEquals(delay, scheduler.nextOpen().delayMillis)
                scheduler.advanceBy(delay)
                facade.connections.last().emit(BleGattEvent.Failed(BleGattFailure.TRANSIENT_LINK))
            }
            assertTrue(assertIs<BleRuntimeState.Reconnecting>(runtime.state).periodic)
        }
    }

    private class TestBluetoothFacade(
        private val gattStartEvent: BleGattEvent? = null,
        private val gattStartResult: Boolean = true,
        private val connectionCreationSupported: Boolean = true,
        private val returningOwnerScanSupported: Boolean = false,
        private val enforceOperationGate: Boolean = false,
        private val receiptStore: AndroidFactoryResetReceiptStore? = null,
    ) : AndroidBluetoothFacade {
        var preflight = BlePreflight()
        var civilTime=12345u to 2
        data class ClockWatcher(val callback:()->Unit,var closed:Boolean=false):BleReconnectLease {
            override fun close() { closed=true }
        }
        val clockWatchers=mutableListOf<ClockWatcher>()
        override fun displayTimeSample()=civilTime
        override fun watchDisplayTimeChanges(callback:()->Unit):BleReconnectLease =
            ClockWatcher(callback).also(clockWatchers::add)
        val scans = mutableListOf<TestScanLease>()
        val returningOwnerScans = mutableListOf<TestScanLease>()
        val resetVerificationScans = mutableListOf<TestScanLease>()
        val connections = mutableListOf<TestGattLease>()
        val factoryResetCleanupReceipts = mutableListOf<ULong>()
        var factoryResetCleanupResult = FactoryResetLocalCleanupResult.CLEARED
        var pendingFactoryResetReceipt: ULong? = null
        var watchBluetooth = false
        var bluetoothTurnedOn: (() -> Unit)? = null
        var bluetoothTurnedOff: (() -> Unit)? = null

        override fun watchBluetoothPower(changed: (on: Boolean) -> Unit): BleReconnectLease? {
            if (!watchBluetooth) return null
            val on = { changed(true) }
            bluetoothTurnedOn = on
            bluetoothTurnedOff = { changed(false) }
            return object : BleReconnectLease {
                override fun close() { if (bluetoothTurnedOn === on) { bluetoothTurnedOn = null; bluetoothTurnedOff = null } }
            }
        }

        override fun preflight(): BlePreflight = preflight

        override fun createScan(observer: (BleScanEvent) -> Unit): BleScanLease =
            TestScanLease(observer).also(scans::add)

        override fun createReturningOwnerScan(observer: (BleScanEvent) -> Unit): BleScanLease? =
            if (returningOwnerScanSupported) TestScanLease(observer).also(returningOwnerScans::add) else null

        override fun stageFactoryResetReceipt(): ULong? {
            if(receiptStore!=null) return receiptStore.stage()
            if (pendingFactoryResetReceipt != null) return null
            pendingFactoryResetReceipt = RESET_RECEIPT
            return RESET_RECEIPT
        }

        var freshSetupRequired = false
        override fun requiresFreshSetupAfterVerifiedReset() = receiptStore?.requiresFreshSetup() ?: freshSetupRequired
        override fun authenticatedSessionReady() {
            if(receiptStore!=null) { receiptStore.authenticatedReady();return }
            freshSetupRequired = false
        }
        override fun loadPendingFactoryResetReceipt(): ULong? = if(receiptStore!=null) receiptStore.load() else pendingFactoryResetReceipt

        override fun clearPendingFactoryResetReceipt(receipt: ULong): Boolean {
            if(receiptStore!=null) return receiptStore.clearExact(receipt)
            if (pendingFactoryResetReceipt != receipt) return false
            pendingFactoryResetReceipt = null
            return true
        }

        override fun createFactoryResetVerificationScan(
            receipt: ULong,
            observer: (BleScanEvent) -> Unit,
        ): BleScanLease? =
            if (receipt == loadPendingFactoryResetReceipt()) {
                TestScanLease(observer).also(resetVerificationScans::add)
            } else {
                null
            }

        override fun completeFactoryResetVerification(receipt: ULong): FactoryResetLocalCleanupResult {
            if(receiptStore!=null) {
                if(receiptStore.load()!=receipt) return FactoryResetLocalCleanupResult.FAILED
                factoryResetCleanupReceipts+=receipt
                if(factoryResetCleanupResult==FactoryResetLocalCleanupResult.FAILED || !receiptStore.completeVerified(receipt))
                    return FactoryResetLocalCleanupResult.FAILED
                return factoryResetCleanupResult
            }
            if (receipt != pendingFactoryResetReceipt) return FactoryResetLocalCleanupResult.FAILED
            factoryResetCleanupReceipts += receipt
            if (factoryResetCleanupResult != FactoryResetLocalCleanupResult.FAILED) {
                pendingFactoryResetReceipt = null
                freshSetupRequired = true
            }
            return factoryResetCleanupResult
        }

        override fun createConnection(
            endpointToken: String,
            purpose: BleConnectionPurpose,
            observer: (BleGattEvent) -> Unit,
        ): BleGattLease? =
            if (connectionCreationSupported) {
                TestGattLease(endpointToken, purpose, observer, gattStartEvent, gattStartResult,enforceOperationGate).also(connections::add)
            } else {
                null
            }
    }

    private class TestScanLease(private val observer: (BleScanEvent) -> Unit) : BleScanLease {
        var started = false
        var closed = false
        override fun start(): Boolean = true.also { started = true }
        override fun close() { closed = true }
        fun emit(event: BleScanEvent) = observer(event)
    }

    private class TestGattLease(
        val endpointToken: String,
        val purpose: BleConnectionPurpose,
        private val observer: (BleGattEvent) -> Unit,
        private val startEvent: BleGattEvent? = null,
        private val startResult: Boolean = true,
        enforceOperationGate: Boolean = false,
    ) : BleGattLease {
        override var pairingResultSupported = false
        override var deviceParametersSupported = false
        var started = false
        var closed = false
        val requestedMtus = mutableListOf<Int>()
        var protocolInfoReads = 0
        var streamSubscriptions = 0
        var remoteSignalReads = 0
        var remoteSignalResult = true
        val commands = mutableListOf<ByteArray>()
        var writeResult = true
        var throwOnWrite = false
        var onCommand: (() -> Unit)? = null
        /** A position enters the current ATT write only (D-287 phone positions). */
        var immediate = false
        val immediateCommands = mutableListOf<ByteArray>()
        private val operationGate = if(enforceOperationGate) AndroidGattOperationGate() else null
        override val immediateCommandAvailable: Boolean get() = immediate
        override fun writeImmediateCommandWithResponse(value: ByteArray): Boolean =
            immediate && writeCommandWithResponse(value).also { if (it) immediateCommands += value.copyOf() }

        override fun start(): Boolean {
            started = true
            operationGate?.let { check(it.beginConnection()) }
            if (startResult) observer(BleGattEvent.GattOpened)
            startEvent?.let(observer)
            return startResult
        }
        override fun requestMtu(mtu: Int): Boolean = (operationGate?.beginMtuRequest() ?: true).also { if(it) requestedMtus += mtu }
        override fun readProtocolInfo(): Boolean = (operationGate?.beginProtocolInfoRead() ?: true).also { if(it) protocolInfoReads += 1 }
        override fun subscribeStreamIndications(): Boolean = (operationGate?.beginIndicationSubscription() ?: true).also { if(it) streamSubscriptions += 1 }
        override fun readRemoteSignal(): Boolean { remoteSignalReads += 1; return remoteSignalResult }
        override fun writeCommandWithResponse(value: ByteArray): Boolean {
            if(operationGate?.beginCommandWrite()==false) return false
            commands += value.copyOf()
            // Simulate the matching Android write callback before application indication.
            operationGate?.let { check(it.acceptCommandWrite()) }
            onCommand?.invoke()
            if(throwOnWrite) throw IllegalStateException("host write failure")
            return writeResult
        }
        override fun close() { closed = true;operationGate?.close() }
        fun emitStale(event: BleGattEvent) { observer(event) }
        fun emit(event: BleGattEvent) {
            operationGate?.let { gate -> when(event) {
                BleGattEvent.ProfileReady -> { check(gate.beginDiscovery());check(gate.acceptProfile()) }
                is BleGattEvent.MtuChanged -> check(gate.acceptMtu())
                is BleGattEvent.ProtocolInfoRead,is BleGattEvent.ProtectedProtocolInfoRead -> check(gate.acceptProtocolInfo())
                BleGattEvent.StreamIndicationsSubscribed -> check(gate.acceptIndicationSubscription())
                is BleGattEvent.StreamIndication -> check(gate.acceptsStreamIndication())
                else -> Unit
            } }
            observer(event)
        }
    }

    private class TestRuntimeScheduler : BleRuntimeScheduler {
        val pending = mutableListOf<TestReconnectLease>()
        var nowMillis = 0L
            private set
        override fun schedule(delayMillis: Long, callback: () -> Unit): BleReconnectLease =
            TestReconnectLease(delayMillis, callback, nowMillis + delayMillis).also(pending::add)

        fun advanceBy(millis: Long) {
            val target = nowMillis + millis
            while (true) {
                val next = pending.filter { !it.closed && !it.ran && it.dueMillis <= target }
                    .minByOrNull { it.dueMillis } ?: break
                nowMillis = next.dueMillis
                next.run()
            }
            nowMillis = target
        }

        fun runNext() {
            val next = nextOpen()
            nowMillis = maxOf(nowMillis, next.dueMillis)
            next.run()
        }

        fun nextOpen(): TestReconnectLease =
            pending.firstOrNull { !it.closed && !it.ran }
                ?: error("Expected a pending runtime timer")

        fun hasOpenTimers(): Boolean = pending.any { !it.closed && !it.ran }
    }

    private class TestReconnectLease(
        val delayMillis: Long,
        private val callback: () -> Unit,
        val dueMillis: Long = delayMillis,
    ) : BleReconnectLease {
        var closed = false
        var ran = false
        override fun close() { closed = true }
        fun run() {
            if (closed || ran) return
            ran = true
            callback()
        }
    }

    private class TestLifecycleOwner : LifecycleOwner {
        val registry = LifecycleRegistry.createUnsafe(this)
        override val lifecycle: Lifecycle get() = registry
    }

    companion object {
        private val CANDIDATE = BleDiscoveredCompanion("opaque-test-token", "Test companion")
        private val RESET_RECEIPT = 0x1122334455667788uL
        private val SECURE_LINK = BleSecurityEvidence(
            encrypted = true,
            authenticatedBond = true,
            applicationAuthorized = true,
        )
        private val AUTHORIZATION_CORRELATION =
            CompanionAuthorizationCorrelation(ByteArray(16) { (0xa0 + it).toByte() })

        private fun authorizationProtocolInfoBytes(sessionNonce: Long): ByteArray =
            CompanionAuthorizationProtocolInfoCodec.encode(
                CompanionAuthorizationProtocolInfo(provisionalSessionNonce = sessionNonce),
            ).value!!

        private fun authorizationPendingEnvelope(sessionNonce: Long, exchangeId:Long=1): ByteArray =
            CompanionProtocolCodec.encodeFragment(
                CompanionFragment(
                    kind = CompanionFrameKind.AUTHORIZATION_CLAIM_STATUS,
                    sessionNonce = sessionNonce,
                    exchangeId = exchangeId,
                    payload = CompanionAuthorizationWireCodec.encodeClaimStatus(
                        CompanionAuthorizationClaimStatus(
                            CompanionAuthorizationPurpose.AUTHORIZE_CONTROLLER,
                            CompanionAuthorizationClaimState.PENDING,
                            AUTHORIZATION_CORRELATION,
                        ),
                    ).value!!,
                ),
            ).value!!

        private fun authorizationDeniedEnvelope(sessionNonce: Long): ByteArray =
            CompanionProtocolCodec.encodeFragment(
                CompanionFragment(
                    kind = CompanionFrameKind.AUTHORIZATION_CLAIM_RESULT,
                    sessionNonce = sessionNonce,
                    exchangeId = 1,
                    payload = CompanionAuthorizationWireCodec.encodeClaimResult(
                        CompanionAuthorizationClaimResult(
                            CompanionAuthorizationPurpose.AUTHORIZE_CONTROLLER,
                            CompanionAuthorizationClaimOutcome.DENIED,
                            CompanionAuthorizationDenyReason.POLICY_DENIED,
                            AUTHORIZATION_CORRELATION,
                        ),
                    ).value!!,
                ),
            ).value!!

        private fun authorizationAcceptedEnvelope(sessionNonce: Long, exchangeId:Long=1): ByteArray =
            CompanionProtocolCodec.encodeFragment(
                CompanionFragment(
                    kind = CompanionFrameKind.AUTHORIZATION_CLAIM_RESULT,
                    sessionNonce = sessionNonce,
                    exchangeId = exchangeId,
                    payload = CompanionAuthorizationWireCodec.encodeClaimResult(
                        CompanionAuthorizationClaimResult(
                            CompanionAuthorizationPurpose.AUTHORIZE_CONTROLLER,
                            CompanionAuthorizationClaimOutcome.ACCEPTED,
                            CompanionAuthorizationDenyReason.NONE,
                            AUTHORIZATION_CORRELATION,
                        ),
                    ).value!!,
                ),
            ).value!!

        private fun protocolInfoBytes(
            capabilities: Int = REQUIRED_ACTION_CAPABILITIES,
            maxFragmentPayloadBytes: Int = 128,
        ): ByteArray = CompanionProtocolCodec.encodeProtocolInfo(
            CompanionProtocolInfo(
                capabilities = capabilities,
                maxFragmentPayloadBytes = maxFragmentPayloadBytes,
            ),
        ).value!!

        private fun snapshot(revision: Long = 9) = CompanionStatusSnapshot(
            revision = revision,
            radio = CompanionRadioState.READY,
            gnss = CompanionGnssState.SEARCHING,
            power = CompanionPowerState.NORMAL,
            positionSharing = CompanionPositionSharingState.STOPPED,
            queuedActionCount = 0,
        )

        private fun snapshotEnvelope(
            sessionNonce: Long,
            eventId: Long,
            snapshot: CompanionStatusSnapshot = snapshot(),
        ): ByteArray = CompanionProtocolCodec.encodeFragment(
            CompanionFragment(
                kind = CompanionFrameKind.SNAPSHOT,
                sessionNonce = sessionNonce,
                exchangeId = eventId,
                payload = CompanionSemanticCodec.encodeStatusSnapshot(snapshot).value!!,
            ),
        ).value!!

        private fun actionResultEnvelope(
            sessionNonce: Long,
            exchangeId: Long,
            result: CompanionActionResult,
        ): ByteArray = CompanionProtocolCodec.encodeFragment(
            CompanionFragment(
                kind = CompanionFrameKind.ACTION_RESULT,
                sessionNonce = sessionNonce,
                exchangeId = exchangeId,
                payload = CompanionSemanticCodec.encodeActionResult(result).value!!,
            ),
        ).value!!

        private fun quickStatus(status: CompanionQuickStatus = CompanionQuickStatus.OK) =
            CompanionActionRequest(CompanionActionKind.QUICK_STATUS, status)

        private fun assertPhase(runtime: BleCompanionRuntime, phase: BleNegotiationPhase) {
            assertEquals(phase, assertIs<BleRuntimeState.Negotiating>(runtime.state).phase)
        }
    }
}

/** Pure correlation tests; metadata here is not an authority provider. Runtime tests use real OTY0. */
class V1TextComposerTest {
    private val ref = CompanionTextReference(17u, 0x05060708u, 3uL)
    private fun request() = CompanionTextSend(ref, 9u, 2u, 1uL, "Hello Trail")
    private fun result(d: Int=1, reason: Int=0, known: Boolean=true) = CompanionTextResult(ref, 9u, 1uL, d, reason,
        if(known) 100uL else 0uL, if(known) 4097u else 0u, if(known) 1uL else 0uL)
    private fun evidence(phase: Int, event: UInt=phase.toUInt(), reason: Int=if(phase in 1..3) 0 else 12) =
        CompanionTextDelivery(ref,event,9u,1uL,100uL,4097u,1uL,phase,reason)
    @Test fun allSixSharedDeliverySequencesRetainTheirMeaning() {
        val cases = listOf(listOf(1) to false, listOf(1,2) to false, listOf(1,2,3) to true,
            listOf(1,2,6,3) to false, emptyList<Int>() to false, listOf(3) to false)
        for((phases,delivered) in cases) {
            val c=V1TextConversation();assertTrue(c.begin(request()))
            for((i,p) in phases.withIndex()) c.receive(evidence(p,(i+1).toUInt()))
            assertEquals(delivered,c.delivered,phases.toString())
        }
    }
    @Test fun acceptedResultAndQueueEventCanRaceInEitherOrder() {
        for(resultFirst in listOf(true,false)) {
            val c=V1TextConversation();c.begin(request())
            if(resultFirst) assertTrue(c.receive(result()))
            assertTrue(c.receive(evidence(1)))
            if(!resultFirst) assertTrue(c.receive(result()))
            assertFalse(c.delivered);assertTrue(c.receive(evidence(2)));assertFalse(c.delivered)
            assertTrue(c.receive(evidence(3)));assertTrue(c.delivered)
            assertFalse(c.receive(evidence(3)))
        }
    }
    @Test fun wrongOriginDoesNotBindButWrongKnownIdentityContains() {
        val c=V1TextConversation();c.begin(request())
        assertFalse(c.receive(result().copy(exchange=8u)))
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,c.phase)
        assertTrue(c.receive(result()));assertTrue(c.receive(evidence(2)))
        assertFalse(c.receive(evidence(3).copy(counter=2uL)))
        assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,c.phase);assertTrue(c.faulted)
        assertFalse(c.receive(evidence(3)));assertFalse(c.delivered)
    }
    @Test fun refusalUnknownAndFailureCannotBecomeDelivered() {
        for(terminal in listOf<CompanionTextRecord>(result(2,4,false),result(3,12,false),evidence(5))) {
            val c=V1TextConversation();c.begin(request());assertTrue(c.receive(terminal))
            val phase=c.phase;assertFalse(c.receive(evidence(3)));assertEquals(phase,c.phase);assertFalse(c.delivered)
        }
    }
    @Test fun contradictionCannotEraseObservedAckButContainsFurtherProcessing() {
        val c=V1TextConversation();c.begin(request());c.receive(evidence(1));c.receive(evidence(2));c.receive(evidence(3))
        assertTrue(c.receive(result()));assertTrue(c.delivered)
        assertFalse(c.receive(result(2,4,false)));assertTrue(c.delivered);assertTrue(c.faulted)
        c.retire();assertTrue(c.delivered);assertFalse(c.currentAttachment)
    }
    @Test fun interruptedHandoffIsUnknownAndPreHandoffIsNotSent() {
        for(handed in listOf(false,true)) {
            val c=V1TextConversation();c.begin(request());c.retire(handed)
            assertEquals(if(handed) BlePacketDeliveryPhase.OUTCOME_UNKNOWN else BlePacketDeliveryPhase.NOT_SENT,c.phase)
            assertNull(c.origin);assertNull(c.received);assertFalse(c.currentAttachment)
        }
    }
    @Test fun newOperationCannotConsumeOldResultOrAck() {
        val c=V1TextConversation();c.begin(request());c.receive(result(3,12,false))
        assertTrue(c.begin(request().copy(exchange=10u,operation=2uL)))
        assertFalse(c.receive(evidence(3)));assertFalse(c.receive(result()))
        assertEquals(BlePacketDeliveryPhase.AWAITING_ACCEPTANCE,c.phase)
    }
    @Test fun receivedCounterReplayAndOutboundCounterReuseAreRefused() {
        val c=V1TextConversation()
        assertTrue(c.receive(CompanionTextReceived(ref,1u,4097u,1uL,"first")))
        assertFalse(c.receive(CompanionTextReceived(ref,2u,4098u,1uL,"replay")));assertEquals("first",c.received)
        c.begin(request());c.receive(result());c.receive(evidence(2));c.receive(evidence(3))
        c.begin(request().copy(exchange=10u,operation=2uL))
        assertFalse(c.receive(result().copy(exchange=10u,operation=2uL)))
        assertEquals(BlePacketDeliveryPhase.OUTCOME_UNKNOWN,c.phase)
    }
    @Test fun validationHasVisibleReasonsForEmptyOversizeAndInvalidScalars() {
        assertNotNull(V1TextComposer.refusal(""));assertNotNull(V1TextComposer.refusal("\uD800"))
        for(n in 85..87) {
            val text="界".repeat(n/3)+"x".repeat(n%3)
            if(n<=86) assertNull(V1TextComposer.refusal(text)) else assertNotNull(V1TextComposer.refusal(text))
        }
        assertNull(V1TextComposer.refusal(" \r\n "))
        for(reason in 1..15) assertTrue(V1TextComposer.reason(reason).isNotBlank())
    }
    @Test fun privateTextIsAbsentFromDiagnosticStrings() {
        val c=V1TextConversation();c.begin(request());c.receive(CompanionTextReceived(ref,1u,4097u,1uL,"private phrase"))
        assertFalse(c.toString().contains("private phrase"))
        assertFalse(V1TextState(received="private phrase").toString().contains("private phrase"))
    }
}

/** Full current OTY0 adapter/controller/owner/runtime graph with the existing host GATT fixture. */
internal class TextCarrierHostFixture(
    val owner: ConnectedDeviceSessionOwner,
    val command: () -> io.github.nbjelanovic.otprotocol.CompanionTextSend,
    val emit: (io.github.nbjelanovic.otprotocol.CompanionTextRecord) -> Unit,
) : AutoCloseable {
    override fun close() = owner.close()
}
