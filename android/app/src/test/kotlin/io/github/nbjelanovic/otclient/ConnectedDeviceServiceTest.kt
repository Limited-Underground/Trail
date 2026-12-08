package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ConnectedDeviceServiceTest {
    @Test fun textTraversesActivityAndOwnerWithoutTruncationAndStopsOnDetach() {
        val service=FakeServiceController();val owner=ConnectedDeviceSessionOwner(104,service);val ui=fixture()
        val recipient=V1QuickStatusRecipient();val text="界".repeat(30)
        assertFalse(ui.controller.submitText(recipient,text))
        ui.controller.onLifecycleStart();ui.controller.chooseBluetoothDeviceMode();ui.controller.startBluetoothService()
        ui.connector.emit(0,ConnectedDeviceServiceConnection.Connected(owner))
        assertTrue(ui.controller.submitText(recipient,text));assertEquals(listOf(recipient to text),service.texts)
        ui.controller.onLifecycleStop();assertFalse(ui.controller.submitText(recipient,text))
        owner.close();assertFalse(owner.submitText(recipient,text));assertEquals(1,service.texts.size)
    }

    @Test
    fun fixedStatusHandleTraversesActivityAndOwnerOnlyWhileLive() {
        val service=FakeServiceController();val owner=ConnectedDeviceSessionOwner(103,service);val ui=fixture()
        val recipient=V1QuickStatusRecipient();val status=io.github.nbjelanovic.otprotocol.CompanionQuickStatus.NEED_ASSISTANCE
        assertFalse(ui.controller.submitQuickStatus(recipient,status))
        ui.controller.onLifecycleStart();ui.controller.chooseBluetoothDeviceMode();ui.controller.startBluetoothService()
        ui.connector.emit(0,ConnectedDeviceServiceConnection.Connected(owner))
        assertTrue(ui.controller.submitQuickStatus(recipient,status))
        assertEquals(listOf(recipient to status),service.quickStatuses)
        ui.controller.onLifecycleStop();assertFalse(ui.controller.submitQuickStatus(recipient,status))
        owner.close();assertFalse(owner.submitQuickStatus(recipient,status))
        assertEquals(1,service.quickStatuses.size)
    }

    @Test
    fun confirmationCarriesExactHandleAndCannotForwardAfterDetachOrOwnerClose() {
        val service = FakeServiceController()
        val owner = ConnectedDeviceSessionOwner(102, service)
        val ui = fixture()
        val offer = V1GroupConfirmationOffer(V1GroupConfirmationAuthority(), 1,
            V1GroupConfirmationRole.JOINER, "ab", 1u, "cd".repeat(32), "123 456", 500)
        ui.controller.onLifecycleStart()
        ui.controller.chooseBluetoothDeviceMode()
        ui.controller.startBluetoothService()
        ui.connector.emit(0, ConnectedDeviceServiceConnection.Connected(owner))
        assertTrue(ui.controller.confirmGroupConfirmation(offer))
        assertTrue(ui.controller.cancelGroupConfirmation(offer))
        assertTrue(service.groupOffers.all { it === offer })
        assertEquals(2, service.groupOffers.size)
        ui.controller.onLifecycleStop()
        assertFalse(ui.controller.confirmGroupConfirmation(offer))
        assertFalse(ui.controller.cancelGroupConfirmation(offer))
        owner.close()
        assertFalse(owner.confirmGroupConfirmation(offer))
        assertFalse(owner.cancelGroupConfirmation(offer))
        assertEquals(2, service.groupOffers.size)
    }

    @Test
    fun groupReviewRefreshForwardsOnlyWhileActivityAndServiceAreOpen() {
        val service = FakeServiceController()
        val owner = ConnectedDeviceSessionOwner(101, service)
        val ui = fixture()
        assertFalse(ui.controller.refreshGroupConfirmation())
        ui.controller.onLifecycleStart()
        ui.controller.chooseBluetoothDeviceMode()
        ui.controller.startBluetoothService()
        ui.connector.emit(0, ConnectedDeviceServiceConnection.Connected(owner))
        assertTrue(ui.controller.refreshGroupConfirmation())
        assertEquals(1, service.groupRefreshCount)
        ui.controller.onLifecycleStop()
        assertFalse(ui.controller.refreshGroupConfirmation())
        owner.close()
        assertFalse(owner.refreshGroupConfirmation())
        assertEquals(1, service.groupRefreshCount)
    }

    @Test
    fun configurationCommandsForwardFromActivityThroughSessionOwnerAndCloseWithLifecycle() {
        val service=FakeServiceController()
        val owner=ConnectedDeviceSessionOwner(101,service)
        val ui=fixture()
        ui.controller.onLifecycleStart()
        ui.controller.chooseBluetoothDeviceMode()
        ui.controller.startBluetoothService()
        ui.connector.emit(0,ConnectedDeviceServiceConnection.Connected(owner))
        assertTrue(ui.controller.readDeviceName())
        assertTrue(ui.controller.writeDeviceName("Exact Unicode é"))
        assertTrue(ui.controller.synchronizeDisplayTime())
        assertTrue(ui.controller.readRadioRegion())
        assertTrue(ui.controller.writeRadioRegion(12))
        assertEquals(listOf("read","write:Exact Unicode é","time","region-read","region-write:12"),service.configurationCommands)
        ui.controller.onLifecycleStop()
        assertFalse(ui.controller.readDeviceName())
        assertFalse(ui.controller.writeDeviceName("late"))
        assertFalse(ui.controller.synchronizeDisplayTime())
        assertFalse(ui.controller.readRadioRegion())
        assertFalse(ui.controller.writeRadioRegion(1))
        assertEquals(5,service.configurationCommands.size)
        owner.close()
        assertFalse(owner.readDeviceName())
        assertFalse(owner.writeDeviceName("late"))
        assertFalse(owner.synchronizeDisplayTime())
        assertFalse(owner.readRadioRegion())
        assertFalse(owner.writeRadioRegion(1))
        assertEquals(5,service.configurationCommands.size)
    }

    @Test
    fun actualAndroidBinderDeclaresThreadGuardedForwardingForEveryConfigurationCommand() {
        val source=java.io.File("src/main/kotlin/io/github/nbjelanovic/otclient/TrailConnectedDeviceService.kt").readText()
        val binder=source.substringAfter("inner class LocalBinder : Binder(), ConnectedDeviceSessionPort {")
        assertTrue(binder.length<source.length)
        for((signature,call) in listOf("readDeviceName()" to "readDeviceName()",
            "writeDeviceName(name: String)" to "writeDeviceName(name)",
            "synchronizeDisplayTime()" to "synchronizeDisplayTime()",
            "readRadioRegion()" to "readRadioRegion()",
            "writeRadioRegion(selectionId: Int)" to "writeRadioRegion(selectionId)")) {
            val body=binder.substringAfter("override fun $signature: Boolean {","").substringBefore('}')
            assertTrue(body.contains("assertMainThread()"),signature)
            assertTrue(body.contains("return attached?.$call == true"),signature)
        }
    }
    @Test
    fun policyRequiresVisibleActionAndNearbyButNotificationDenialDoesNotBlock() {
        assertEquals(
            ConnectedDeviceServiceStartFailure.NOT_VISIBLE_USER_ACTION,
            ConnectedDeviceForegroundServicePolicy.admit(
                visibleUserAction = false,
                nearbyPermissionGranted = true,
                notificationPermissionState = NotificationPermissionState.GRANTED,
            ).failure,
        )
        assertEquals(
            ConnectedDeviceServiceStartFailure.NEARBY_PERMISSION_MISSING,
            ConnectedDeviceForegroundServicePolicy.admit(
                visibleUserAction = true,
                nearbyPermissionGranted = false,
                notificationPermissionState = NotificationPermissionState.DENIED,
            ).failure,
        )
        val admitted = ConnectedDeviceForegroundServicePolicy.admit(
            visibleUserAction = true,
            nearbyPermissionGranted = true,
            notificationPermissionState = NotificationPermissionState.DENIED,
        )
        assertTrue(admitted.allowed)
        assertTrue(admitted.reducedNotificationVisibility)
        assertNull(admitted.failure)
    }

    @Test
    fun lifecycleAndModeChangesNeverStartServiceWithoutExplicitStartAction() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.refreshPermissionState()
        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        assertEquals(0, fixture.connector.startCount)
        assertEquals(0, fixture.connector.bindCount)

        fixture.controller.startBluetoothService()
        assertEquals(1, fixture.connector.startCount)
        assertEquals(1, fixture.connector.bindCount)
    }

    @Test
    fun nearbyPermissionIsRereadAtTheVisibleStartBoundary() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.permissions.state = NearbyDevicesPermissionState.MISSING

        fixture.controller.startBluetoothService()

        assertEquals(0, fixture.connector.startCount)
        val state = assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state)
        assertEquals(ConnectedDeviceServiceUiState.START_FAILED, state.serviceState)
        assertEquals(ConnectedDeviceServiceStartFailure.NEARBY_PERMISSION_MISSING, state.serviceFailure)
    }

    @Test
    fun deniedNotificationPermissionStillStartsAndIsReportedAsReducedVisibility() {
        val fixture = fixture(notificationState = NotificationPermissionState.DENIED)
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(FakePort(7)))

        val state = assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state)
        assertEquals(ConnectedDeviceServiceUiState.RUNNING, state.serviceState)
        assertEquals(NotificationPermissionState.DENIED, state.notificationPermissionState)
        assertEquals(1, fixture.connector.startCount)
    }

    @Test
    fun synchronousBindFailureClosesReturnedLeaseAndStopsStartedService() {
        val fixture = fixture()
        fixture.connector.synchronousConnection = ConnectedDeviceServiceConnection.Disconnected
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()

        fixture.controller.startBluetoothService()

        assertEquals(1, fixture.connector.stopCount)
        assertEquals(1, fixture.connector.bindings.single().closeCount)
        val state = assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state)
        assertEquals(ConnectedDeviceServiceUiState.START_FAILED, state.serviceState)
    }

    @Test
    fun staleOldBindingCallbackCannotReplaceReboundPort() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        val first = FakePort(11)
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(first))

        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        val second = FakePort(12)
        fixture.connector.emit(1, ConnectedDeviceServiceConnection.Connected(second))
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Disconnected)
        second.emit(second.state.copy(runtimeState = BleRuntimeState.Scanning(emptyList())))

        assertIs<BleRuntimeState.Scanning>(assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).runtimeState)
        assertEquals(0, fixture.connector.stopCount)
        assertEquals(1, first.observationCloseCount)
    }

    // I-242: the open Diagnostics screen is sent again to the service after the screen comes back.
    @Test
    fun diagnosticsRequestFollowsTheScreenAcrossServiceReattachment() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        val first = FakePort(11)
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(first))
        fixture.controller.setDiagnosticsActive(true)
        assertEquals(listOf(true), first.diagnostics)

        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        val second = FakePort(12)
        fixture.connector.emit(1, ConnectedDeviceServiceConnection.Connected(second))
        assertEquals(listOf(true), second.diagnostics)

        fixture.controller.setDiagnosticsActive(false)
        assertEquals(listOf(true, false), second.diagnostics)
        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        val third = FakePort(13)
        fixture.connector.emit(2, ConnectedDeviceServiceConnection.Connected(third))
        assertEquals(emptyList(), third.diagnostics)
    }

    @Test
    fun activityCloseUnbindsOnlyWhileExplicitModeExitStopsService() {
        val closed = fixture()
        closed.controller.onLifecycleStart()
        closed.controller.chooseBluetoothDeviceMode()
        closed.controller.startBluetoothService()
        closed.connector.emit(0, ConnectedDeviceServiceConnection.Connected(FakePort(20)))
        closed.controller.close()
        assertEquals(0, closed.connector.stopCount)
        assertEquals(1, closed.connector.closeCount)
        assertEquals(1, closed.connector.bindings.single().closeCount)

        val stopped = fixture()
        stopped.controller.onLifecycleStart()
        stopped.controller.chooseBluetoothDeviceMode()
        stopped.controller.startBluetoothService()
        stopped.connector.emit(0, ConnectedDeviceServiceConnection.Connected(FakePort(21)))
        stopped.controller.returnToModeChoice()
        assertEquals(1, stopped.connector.stopCount)
        assertEquals(TrailAppUiState.ChooseMode, stopped.controller.state)
    }

    @Test
    fun activityLifecycleStopCancelsServiceOwnedFactoryResetConfirmationBeforeUnbinding() {
        val fixture = fixture()
        val port = FakePort(22).also {
            it.state = it.state.copy(factoryResetConfirmationVisible = true)
        }
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))
        assertTrue(assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).factoryResetConfirmationVisible)

        fixture.controller.onLifecycleStop()

        assertEquals(1, port.cancelFactoryResetConfirmationCount)
        assertEquals(1, port.observationCloseCount)
        assertFalse(assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).factoryResetConfirmationVisible)
        fixture.controller.close()
    }

    @Test
    fun replacementActivityObservesOnlyAnExistingOwnerWithoutStartingOrClaiming() {
        val connector = FakeConnector().apply {
            synchronousConnection = ConnectedDeviceServiceConnection.Connected(FakePort(41))
        }
        val first = fixture(connector = connector)
        first.controller.onLifecycleStart()
        first.controller.chooseBluetoothDeviceMode()
        first.controller.startBluetoothService()
        assertEquals(1, connector.startCount)

        first.controller.onLifecycleStop()
        first.controller.close()
        val recreated = fixture(connector = connector)
        recreated.controller.onLifecycleStart()

        assertEquals(ConnectedDeviceServiceUiState.RUNNING,
            assertIs<TrailAppUiState.BluetoothDevice>(recreated.controller.state).serviceState)
        assertEquals(1, connector.startCount)
        assertEquals(2, connector.bindCount)

        recreated.controller.chooseLocalTestMode()
        assertEquals(1, connector.stopCount)
    }

    @Test
    fun permissionRevocationStopsOnceAndLatePortStateCannotReviveService() {
        val fixture = fixture()
        val port = FakePort(41)
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))

        fixture.permissions.state = NearbyDevicesPermissionState.MISSING
        fixture.controller.refreshPermissionState()
        port.emit(port.state.copy(runtimeState = BleRuntimeState.Scanning(emptyList())))

        assertEquals(1, fixture.connector.stopCount)
        assertEquals(1, port.observationCloseCount)
        val state = assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state)
        assertEquals(NearbyDevicesPermissionState.MISSING, state.permissionState)
        assertEquals(ConnectedDeviceServiceUiState.START_REQUIRED, state.serviceState)
    }

    @Test
    fun generationZeroBindingPromotesOnlyAfterOwnerGenerationAppears() {
        val fixture = fixture()
        val port = FakePort(0)
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))
        assertEquals(
            ConnectedDeviceServiceUiState.STARTING,
            assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).serviceState,
        )

        port.generation = 51
        port.emit(port.state.copy(runtimeState = BleRuntimeState.Idle))
        assertEquals(
            ConnectedDeviceServiceUiState.RUNNING,
            assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).serviceState,
        )
        val startupDeadline = fixture.startupScheduler.leases.single()
        assertEquals(10_000L, startupDeadline.delayMillis)
        assertEquals(1, startupDeadline.closeCount)
    }

    @Test
    fun generationZeroStartupDeadlineStopsOrphanedServiceAndPublishesFailure() {
        val fixture = fixture()
        val port = FakePort(0)
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))

        assertEquals(10_000L, fixture.startupScheduler.leases.single().delayMillis)
        fixture.startupScheduler.fire(0)

        assertEquals(1, fixture.connector.stopCount)
        assertEquals(1, fixture.connector.bindings.single().closeCount)
        assertEquals(
            ConnectedDeviceServiceUiState.START_FAILED,
            assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).serviceState,
        )
    }

    @Test
    fun staleStartupDeadlineAfterRebindCannotStopCurrentService() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(FakePort(0)))
        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        val current = FakePort(71)
        fixture.connector.emit(1, ConnectedDeviceServiceConnection.Connected(current))

        val deadlines = fixture.startupScheduler.leases
        assertEquals(listOf(10_000L, 1_000L), deadlines.map { it.delayMillis })
        assertEquals(listOf(1, 1), deadlines.map { it.closeCount })
        fixture.startupScheduler.fire(0)
        fixture.startupScheduler.fire(1)

        assertEquals(0, fixture.connector.stopCount)
        assertEquals(
            ConnectedDeviceServiceUiState.RUNNING,
            assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).serviceState,
        )
    }

    @Test
    fun lifecycleRebindDoesNotRetryAuthorizationClaim() {
        val fixture = fixture()
        val port = FakePort(61)
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.startBluetoothService()
        fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))
        fixture.controller.selectBluetoothDevice("opaque-one")
        assertEquals(1, port.authorizeCount)

        fixture.controller.onLifecycleStop()
        fixture.controller.onLifecycleStart()
        fixture.connector.emit(1, ConnectedDeviceServiceConnection.Connected(port))

        assertEquals(1, port.authorizeCount)
        assertEquals(1, fixture.connector.startCount)
    }

    @Test
    fun observerRequestedModeExitDuringStartingPreventsServiceLaunch() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.observe { state ->
            if (
                state is TrailAppUiState.BluetoothDevice &&
                state.serviceState == ConnectedDeviceServiceUiState.STARTING
            ) {
                fixture.controller.returnToModeChoice()
            }
        }

        fixture.controller.startBluetoothService()

        assertEquals(0, fixture.connector.startCount)
        assertEquals(1, fixture.connector.stopCount)
        assertEquals(TrailAppUiState.ChooseMode, fixture.controller.state)
    }

    @Test
    fun observerLifecycleStopDuringStartingPreventsBackgroundServiceLaunch() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.observe { state ->
            if (
                state is TrailAppUiState.BluetoothDevice &&
                state.serviceState == ConnectedDeviceServiceUiState.STARTING
            ) {
                fixture.controller.onLifecycleStop()
            }
        }

        fixture.controller.startBluetoothService()

        assertEquals(0, fixture.connector.startCount)
        assertEquals(0, fixture.connector.bindCount)
        assertEquals(
            ConnectedDeviceServiceUiState.START_REQUIRED,
            assertIs<TrailAppUiState.BluetoothDevice>(fixture.controller.state).serviceState,
        )
    }

    @Test
    fun observerCloseWinsOverQueuedLifecycleAndModeChangesWithoutStartingService() {
        val fixture = fixture()
        fixture.controller.onLifecycleStart()
        fixture.controller.chooseBluetoothDeviceMode()
        fixture.controller.observe { state ->
            if (
                state is TrailAppUiState.BluetoothDevice &&
                state.serviceState == ConnectedDeviceServiceUiState.STARTING
            ) {
                fixture.controller.onLifecycleStop()
                fixture.controller.returnToModeChoice()
                fixture.controller.close()
            }
        }

        fixture.controller.startBluetoothService()

        assertEquals(0, fixture.connector.startCount)
        assertEquals(1, fixture.connector.closeCount)
        assertEquals(0, fixture.connector.stopCount)
    }

    @Test
    fun synchronousPortPublicationCannotRetainObservationAfterModeStopOrClose() {
        listOf("mode", "stop", "close").forEachIndexed { index, action ->
            val fixture = fixture()
            val port = FakePort(80L + index)
            fixture.controller.onLifecycleStart()
            fixture.controller.chooseBluetoothDeviceMode()
            fixture.controller.startBluetoothService()
            var acted = false
            fixture.controller.observe { state ->
                if (
                    !acted && state is TrailAppUiState.BluetoothDevice &&
                    state.serviceState == ConnectedDeviceServiceUiState.RUNNING
                ) {
                    acted = true
                    when (action) {
                        "mode" -> fixture.controller.returnToModeChoice()
                        "stop" -> fixture.controller.onLifecycleStop()
                        else -> fixture.controller.close()
                    }
                }
            }

            fixture.connector.emit(0, ConnectedDeviceServiceConnection.Connected(port))
            port.emit(port.state.copy(runtimeState = BleRuntimeState.Scanning(emptyList())))

            assertEquals(1, port.observationCloseCount, action)
            assertEquals(1, fixture.connector.bindings.single().closeCount, action)
        }
    }

    @Test
    fun notificationTextIsFixedAndContainsNoDynamicIdentityFields() {
        assertEquals("Limited Underground MeshTrail", CONNECTED_DEVICE_NOTIFICATION_TITLE)
        assertEquals("MeshTrail is running in the background.", CONNECTED_DEVICE_NOTIFICATION_TEXT)
        val combined = "$CONNECTED_DEVICE_NOTIFICATION_TITLE $CONNECTED_DEVICE_NOTIFICATION_TEXT".lowercase()
        listOf("address", "token", "correlation", "message", "candidate").forEach {
            assertFalse(combined.contains(it))
        }
    }

    @Test
    fun serviceObservationStartsBeforeActivationAndSurvivesEveryUiLease() {
        val controller = FakeServiceController().apply { emitOnStart = true }
        val observation = RecordingLifecycleObserver()
        val owner = ConnectedDeviceSessionOwner(91, controller, observation)
        assertEquals(listOf(BleRuntimeState.Idle, BleRuntimeState.Scanning(emptyList())), observation.events)
        val initial = observation.events.size
        val leases = List(4) { owner.observe {}!! }
        assertNull(owner.observe {})
        assertEquals(initial, observation.events.size, "UI subscriptions cannot duplicate diagnostic events")
        leases.forEach { it.close() }
        controller.emitBluetooth(BleRuntimeState.Idle)
        assertEquals(initial + 1, observation.events.size, "Recording continues without a UI")
        val rebound = owner.observe {}!!
        assertEquals(initial + 1, observation.events.size)
        controller.emitBluetooth(BleRuntimeState.Scanning(emptyList()))
        assertEquals(initial + 2, observation.events.size)
        rebound.close()
        assertEquals(0, observation.closeCount)
        owner.close()
        owner.close()
        assertEquals(1, observation.closeCount)
    }

    @Test
    fun serviceObservationFailureCannotInterruptControllerOrUiState() {
        val controller = FakeServiceController()
        val observation = RecordingLifecycleObserver().apply { failState = true; failClose = true }
        val owner = ConnectedDeviceSessionOwner(92, controller, observation)
        var uiEvents = 0
        owner.observe { uiEvents += 1 }
        controller.emitBluetooth(BleRuntimeState.Scanning(emptyList()))
        assertEquals(2, uiEvents)
        assertIs<BleRuntimeState.Scanning>(owner.state.runtimeState)
        owner.scan()
        assertEquals(1, controller.scanCount)
        owner.close()
        owner.close()
        assertEquals(1, controller.closeCount)
        assertEquals(1, observation.closeCount)
    }

    @Test
    fun serviceObservationRejectsCapturedControllerCallbacksAfterClose() {
        val controller = FakeServiceController()
        val observation = RecordingLifecycleObserver()
        val owner = ConnectedDeviceSessionOwner(93, controller, observation)
        val late = controller.observer!!
        val oldState = controller.state
        owner.close()
        val count = observation.events.size
        late(oldState)
        assertEquals(count, observation.events.size)
        assertEquals(1, observation.closeCount)
        assertIs<BleRuntimeState.Closed>(owner.state.runtimeState)
    }

    @Test
    fun failedActivationReleasesObservationAndLeavesControllerForCallerCleanup() {
        val controller = FakeServiceController().apply { emitOnStart = true; failStart = true }
        val observation = RecordingLifecycleObserver()
        assertFailsWith<IllegalStateException> { ConnectedDeviceSessionOwner(94, controller, observation) }
        assertEquals(1, observation.closeCount)
        val count = observation.events.size
        controller.emitBluetooth(BleRuntimeState.Idle)
        assertEquals(count, observation.events.size)
        assertEquals(0, controller.closeCount)
        controller.close() // Same cleanup responsibility as the Android service factory.
        assertEquals(1, controller.closeCount)
    }

    @Test
    fun controllerCleanupFailureStillEndsObservationOnceAndInvalidatesOwner() {
        for (detachFails in listOf(false, true)) {
            val controller = FakeServiceController().apply { failDetach = detachFails; failClose = !detachFails }
            val observation = RecordingLifecycleObserver()
            val owner = ConnectedDeviceSessionOwner(95, controller, observation)
            assertFailsWith<IllegalStateException> { owner.close() }
            owner.close()
            assertEquals(1, controller.closeCount)
            assertEquals(1, observation.closeCount)
            assertIs<BleRuntimeState.Closed>(owner.state.runtimeState)
        }
    }

    @Test
    fun invalidGenerationReleasesAcquiredObservation() {
        val observation = RecordingLifecycleObserver()
        assertFailsWith<IllegalArgumentException> {
            ConnectedDeviceSessionOwner(0, FakeServiceController(), observation)
        }
        assertEquals(1, observation.closeCount)
    }

    private class RecordingLifecycleObserver : ConnectedDeviceSessionLifecycleObserver {
        val events = mutableListOf<BleRuntimeState>()
        var closeCount = 0
        var failState = false
        var failClose = false
        override fun onState(state: TrailAppUiState.BluetoothDevice) {
            events += state.runtimeState
            if (failState) error("diagnostic observer failure")
        }
        override fun close() {
            closeCount += 1
            if (failClose) error("diagnostic cleanup failure")
        }
    }

    @Test
    fun serviceOwnerClosesControllerExactlyOnceAndRejectsCommandsAfterClose() {
        val controller = FakeServiceController()
        val owner = ConnectedDeviceSessionOwner(31, controller)
        assertEquals(1, controller.chooseBluetoothCount)
        assertEquals(1, controller.lifecycleStartCount)

        owner.scan()
        owner.close()
        owner.close()
        owner.scan()

        assertEquals(1, controller.scanCount)
        assertEquals(1, controller.closeCount)
        assertIs<BleRuntimeState.Closed>(owner.state.runtimeState)
    }

    @Test
    fun serviceOwnerContainsThrowingObserverAndLeaseCloseCannotRemoveAnotherObserver() {
        val controller = FakeServiceController()
        val owner = ConnectedDeviceSessionOwner(32, controller)
        assertNull(owner.observe { error("hostile immediate observer") })
        var firstCount = 0
        var secondCount = 0
        val first = owner.observe { firstCount += 1 }!!
        owner.observe { secondCount += 1 }!!

        first.close()
        controller.emitBluetooth(BleRuntimeState.Scanning(emptyList()))

        assertEquals(1, firstCount)
        assertEquals(2, secondCount)
        assertIs<BleRuntimeState.Scanning>(owner.state.runtimeState)
    }

    @Test
    fun laterThrowingObserverIsDetachedWithoutSilencingHealthyObserver() {
        val controller = FakeServiceController()
        val owner = ConnectedDeviceSessionOwner(33, controller)
        var hostileCount = 0
        var healthyCount = 0
        owner.observe {
            hostileCount += 1
            if (hostileCount > 1) error("hostile update observer")
        }
        owner.observe { healthyCount += 1 }

        controller.emitBluetooth(BleRuntimeState.Scanning(emptyList()))
        controller.emitBluetooth(BleRuntimeState.Idle)

        assertEquals(2, hostileCount)
        assertEquals(3, healthyCount)
        assertIs<BleRuntimeState.Idle>(owner.state.runtimeState)
    }

    private fun fixture(
        notificationState: NotificationPermissionState = NotificationPermissionState.GRANTED,
        connector: FakeConnector = FakeConnector(),
    ): Fixture {
        val permissions = MutablePermissionReader(NearbyDevicesPermissionState.GRANTED)
        val scheduler = FakeStartupScheduler()
        return Fixture(
            controller = TrailActivityController(
                localController = CompanionAppController(FakeCompanionTransport()),
                permissionReader = permissions,
                notificationPermissionReader = NotificationPermissionReader { notificationState },
                serviceConnector = connector,
                serviceStartupScheduler = scheduler,
            ),
            permissions = permissions,
            connector = connector,
            startupScheduler = scheduler,
        )
    }

    private data class Fixture(
        val controller: TrailActivityController,
        val permissions: MutablePermissionReader,
        val connector: FakeConnector,
        val startupScheduler: FakeStartupScheduler,
    )

    private class MutablePermissionReader(var state: NearbyDevicesPermissionState) : NearbyDevicesPermissionReader {
        override fun current(): NearbyDevicesPermissionState = state
    }

    private class FakeConnector : ConnectedDeviceServiceConnector {
        var startCount = 0
        var running = false
        var bindCount = 0
        var stopCount = 0
        var closeCount = 0
        var startFailure: ConnectedDeviceServiceStartFailure? = null
        var synchronousConnection: ConnectedDeviceServiceConnection? = null
        val callbacks = mutableListOf<(ConnectedDeviceServiceConnection) -> Unit>()
        val bindings = mutableListOf<FakeBinding>()

        override fun startFromVisibleUserAction(): ConnectedDeviceServiceStartFailure? {
            startCount += 1
            if (startFailure == null) running = true
            return startFailure
        }

        override fun bind(observer: (ConnectedDeviceServiceConnection) -> Unit): ConnectedDeviceServiceBinding {
            bindCount += 1
            callbacks += observer
            synchronousConnection?.let(observer)
            return FakeBinding().also(bindings::add)
        }

        override fun bindExisting(observer: (ConnectedDeviceServiceConnection) -> Unit): ConnectedDeviceServiceBinding? =
            if (running) bind(observer) else null

        override fun stopService() {
            running = false
            stopCount += 1
        }

        override fun close() {
            closeCount += 1
        }

        fun emit(index: Int, event: ConnectedDeviceServiceConnection) = callbacks[index](event)
    }

    private class FakeBinding : ConnectedDeviceServiceBinding {
        var closeCount = 0
        override fun close() {
            closeCount += 1
        }
    }

    private class FakeStartupScheduler : BleRuntimeScheduler {
        val leases = mutableListOf<FakeDeadline>()

        override fun schedule(delayMillis: Long, callback: () -> Unit): BleReconnectLease =
            FakeDeadline(delayMillis, callback).also(leases::add)

        fun fire(index: Int) = leases[index].callback()
    }

    private class FakeDeadline(val delayMillis: Long, val callback: () -> Unit) : BleReconnectLease {
        var closeCount = 0
        override fun close() {
            closeCount += 1
        }
    }

    private class FakePort(override var generation: Long) : ConnectedDeviceSessionPort {
        override var state = TrailAppUiState.BluetoothDevice(
            runtimeState = BleRuntimeState.Idle,
            permissionState = NearbyDevicesPermissionState.GRANTED,
            permissionRequestInFlight = false,
            permissionWasDenied = false,
            authorizationState = DeviceAuthorizationUiState.None,
            serviceState = ConnectedDeviceServiceUiState.RUNNING,
        )
        var observationCloseCount = 0
        var authorizeCount = 0
        var cancelFactoryResetConfirmationCount = 0
        val diagnostics = mutableListOf<Boolean>()
        override fun setDiagnosticsActive(active: Boolean) { diagnostics += active }
        private var observer: ((TrailAppUiState.BluetoothDevice) -> Unit)? = null

        override fun observe(
            observer: (TrailAppUiState.BluetoothDevice) -> Unit,
        ): ConnectedDeviceStateObservation {
            this.observer = observer
            observer(state)
            return ConnectedDeviceStateObservation {
                if (this.observer === observer) this.observer = null
                observationCloseCount += 1
            }
        }

        fun emit(next: TrailAppUiState.BluetoothDevice) {
            state = next
            observer?.invoke(next)
        }

        override fun refreshPermissionState() = Unit
        override fun scan() = Unit
        override fun authorize(endpointToken: String) {
            authorizeCount += 1
        }
        override fun disconnect() = Unit
        override fun submitAction(request: CompanionActionRequest): Boolean = true
        override fun cancelFactoryResetConfirmation() {
            cancelFactoryResetConfirmationCount += 1
            emit(state.copy(factoryResetConfirmationVisible = false))
        }
    }

    private class FakeServiceController : TrailServiceController {
        var groupRefreshCount = 0
        // Command-forwarding fixture only, never used as authentication/production evidence.
        val texts=mutableListOf<Pair<V1QuickStatusRecipient,String>>()
        override fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean { texts.add(recipient to text);return true }
        val quickStatuses=mutableListOf<Pair<V1QuickStatusRecipient,io.github.nbjelanovic.otprotocol.CompanionQuickStatus>>()
        override fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean {
            quickStatuses += recipient to status; return true
        }
        val groupOffers = mutableListOf<V1GroupConfirmationOffer>()
        override fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
            groupOffers += offer; return true
        }
        override fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
            groupOffers += offer; return true
        }
        override fun refreshGroupConfirmation(): Boolean { groupRefreshCount += 1; return true }
        val configurationCommands=mutableListOf<String>()
        override fun readRadioRegion(): Boolean { configurationCommands += "region-read"; return true }
        override fun writeRadioRegion(selectionId: Int): Boolean { configurationCommands += "region-write:$selectionId"; return true }
        override fun readDeviceName(): Boolean { configurationCommands += "read";return true }
        override fun writeDeviceName(name: String): Boolean { configurationCommands += "write:$name";return true }
        override fun synchronizeDisplayTime(): Boolean { configurationCommands += "time";return true }
        override var state: TrailAppUiState = TrailAppUiState.ChooseMode
        var observer: ((TrailAppUiState) -> Unit)? = null
        var chooseBluetoothCount = 0
        var lifecycleStartCount = 0
        var scanCount = 0
        var closeCount = 0
        var emitOnStart = false
        var failStart = false
        var failDetach = false
        var failClose = false

        override fun observe(observer: ((TrailAppUiState) -> Unit)?) {
            if (observer == null && failDetach) error("detach failure")
            this.observer = observer
            observer?.invoke(state)
        }

        override fun chooseBluetoothDeviceMode() {
            chooseBluetoothCount += 1
            emitBluetooth(BleRuntimeState.Idle)
        }

        override fun onLifecycleStart() {
            lifecycleStartCount += 1
            if (emitOnStart) emitBluetooth(BleRuntimeState.Scanning(emptyList()))
            if (failStart) error("activation failure")
        }

        override fun scanBluetoothDevices() {
            scanCount += 1
        }

        fun emitBluetooth(runtimeState: BleRuntimeState) {
            state = TrailAppUiState.BluetoothDevice(
                runtimeState = runtimeState,
                permissionState = NearbyDevicesPermissionState.GRANTED,
                permissionRequestInFlight = false,
                permissionWasDenied = false,
                authorizationState = DeviceAuthorizationUiState.None,
                serviceState = ConnectedDeviceServiceUiState.RUNNING,
            )
            observer?.invoke(state)
        }

        override fun close() {
            closeCount += 1
            if (failClose) error("controller close failure")
        }

        override fun onLifecycleStop() = Unit
        override fun chooseLocalTestMode() = Unit
        override fun returnToModeChoice() = Unit
        override fun chooseLocalDevice() = Unit
        override fun cancelLocalSelection() = Unit
        override fun connectLocalDevice(endpointToken: String) = Unit
        override fun disconnectLocalDevice() = Unit
        override fun retryLocalSelection() = Unit
        override fun submitLocalAction(request: CompanionActionRequest) = Unit
        override fun beginNearbyDevicesPermissionRequest(): Boolean = false
        override fun onNearbyDevicesPermissionResult() = Unit
        override fun refreshPermissionState() = Unit
        override fun startBluetoothService() = Unit
        override fun selectBluetoothDevice(endpointToken: String) = Unit
        override fun disconnectBluetoothDevice() = Unit
        override fun submitBluetoothAction(request: CompanionActionRequest): Boolean = false
    }
}
