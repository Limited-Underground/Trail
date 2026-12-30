package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionActionRequest

/**
 * Activity-scoped presentation owner. Local test state lives here; real Bluetooth authority lives
 * only behind [ConnectedDeviceSessionPort]. Unbinding or Activity destruction never stops it.
 * One controller serves the Activity across a configuration change (I-150), so its binding, and a
 * bound-only owner behind it, survive turning the phone.
 */
class TrailActivityController(
    private val localController: CompanionAppController?,
    private val permissionReader: NearbyDevicesPermissionReader,
    private val notificationPermissionReader: NotificationPermissionReader,
    private val serviceConnector: ConnectedDeviceServiceConnector,
    private val serviceStartupScheduler: BleRuntimeScheduler,
    private val threadVerifier: BleRuntimeThreadVerifier = CreationThreadBleRuntimeVerifier(),
    private val bluetoothRetryRefusalObserver: (BluetoothRecoveryRefusal) -> Unit = {},
    private val backgroundChoice: BackgroundConnectionChoice = NoSavedBackgroundConnection,
    /** D-309 (I-249): Device > Disconnect, remembered until the person asks to connect. */
    private val stayDisconnected: StayDisconnectedChoice = NoSavedStayDisconnected,
    /** I-589: the person confirmed Disconnect; for the operation log. */
    private val disconnectConfirmed: () -> Unit = {},
) : TrailUiController, TrailLifecycleController {
    override var state: TrailAppUiState = TrailAppUiState.ChooseMode
        private set

    private var mode: TrailConnectionMode? = null
    private var permissionState = permissionReader.current()
    private var permissionRequestInFlight = false
    private var permissionWasDenied = false
    private var serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
    private var serviceFailure: ConnectedDeviceServiceStartFailure? = null
    private var notificationPermissionState = notificationPermissionReader.current()
    private var serviceRequested = false
    private var serviceLaunchSubmitted = false
    private var binding: ConnectedDeviceServiceBinding? = null
    private var port: ConnectedDeviceSessionPort? = null
    // I-242: the Diagnostics screen is open. Sent again to each newly admitted service observation.
    private var diagnosticsRequested = false
    private var portObservation: ConnectedDeviceStateObservation? = null
    private var serviceStartupDeadline: BleReconnectLease? = null
    private var portGeneration = 0L
    private var observer: ((TrailAppUiState) -> Unit)? = null
    private var deliveringObserver = false
    private var bindingGeneration = 0L
    private var activeBindingGeneration = 0L
    private enum class BindingRoute { EXPLICIT_START, EXISTING, RETURNING_OWNER }
    private var bindingRoute = BindingRoute.EXPLICIT_START
    private val bindingIsAttachment get() = bindingRoute != BindingRoute.EXPLICIT_START
    private var returningOwnerAttempted = false
    // D-309 (I-249): after the person's Disconnect, opening the app again doesn't look for the device.
    private var returningOwnerSuppressed = runCatching { stayDisconnected.load() }.getOrDefault(false)
    private var returningOwnerFromModeChoice = false
    /** I-593: Add a new device was tapped with no connection service yet; the scan starts once it is there. */
    private var scanWhenConnected = false
    /** I-604: the person's Disconnect ended with no connection held here; a service still running is told to connect. */
    private var connectWhenConnected = false
    private var retiringPendingAttachment = false
    private var bindingSubmissionInFlight = false
    private var observationToken: Any? = null
    private var deferredConnection: Pair<Long, ConnectedDeviceServiceConnection>? = null
    private var lifecycleActive = false
    private var closed = false
    private var deferredLifecycleActive: Boolean? = null
    private var deferredReturnToModeChoice = false
    private var closeDeferred = false
    /** I-223: the saved Background connection choice is applied once per time the app comes on screen. */
    private var backgroundRestoreChecked = false

    init {
        requireOwnerThread()
        localController?.observe(::onLocalState)
    }

    override fun observe(observer: ((TrailAppUiState) -> Unit)?) {
        requireOwnerThread()
        if (closed || deliveringObserver) return
        this.observer = observer
        deliver(observer, state)
    }

    override fun chooseLocalTestMode() {
        requireOwnerThread()
        val localController = localController ?: return
        if (!canMutate()) return
        stopServiceIfOwned(forceStop = true)
        mode = TrailConnectionMode.LOCAL_TEST
        publish(TrailAppUiState.LocalTest(localController.state))
    }

    override fun chooseBluetoothDeviceMode() {
        requireOwnerThread()
        if (!canMutate()) return
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE && permissionRequestInFlight) return
        releaseLocalSession()
        scanWhenConnected = false
        // Connect device is the person asking to connect; D-309 (I-249): a kept Disconnect ends here.
        endKeptDisconnect()
        mode = TrailConnectionMode.BLUETOOTH_DEVICE
        permissionRequestInFlight = false
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        if (permissionState != NearbyDevicesPermissionState.GRANTED) {
            stopServiceIfOwned(forceStop = true)
        }
        serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
        serviceFailure = null
        publishBluetooth()
    }

    override fun returnToModeChoice() {
        requireOwnerThread()
        if (deliveringObserver && !closed) {
            deferredReturnToModeChoice = true
            return
        }
        if (!canMutate()) return
        returnToModeChoiceNow()
    }

    private fun returnToModeChoiceNow() {
        returningOwnerSuppressed = true
        // D-258: the person left Bluetooth mode, so a phone restart must not reconnect by itself (D-257).
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) saveBackgroundChoice(false)
        releaseLocalSession()
        stopServiceIfOwned(forceStop = mode == TrailConnectionMode.BLUETOOTH_DEVICE)
        mode = null
        permissionRequestInFlight = false
        publish(TrailAppUiState.ChooseMode)
    }

    override fun chooseLocalDevice() = localOnly { it.chooseDevice() }
    override fun cancelLocalSelection() = localOnly { it.cancelSelection() }
    override fun connectLocalDevice(endpointToken: String) = localOnly { it.connect(endpointToken) }
    override fun disconnectLocalDevice() = localOnly { it.disconnect() }
    override fun retryLocalSelection() = localOnly { it.retrySelection() }
    override fun submitLocalAction(request: CompanionActionRequest) = localOnly { it.submitAction(request) }

    override fun beginNearbyDevicesPermissionRequest(): Boolean {
        requireOwnerThread()
        if (
            !canMutate() || mode != TrailConnectionMode.BLUETOOTH_DEVICE || permissionRequestInFlight ||
            permissionReader.current() != NearbyDevicesPermissionState.MISSING
        ) return false
        permissionState = NearbyDevicesPermissionState.MISSING
        permissionRequestInFlight = true
        publishBluetooth()
        return true
    }

    override fun onNearbyDevicesPermissionResult() {
        requireOwnerThread()
        if (!canMutate() || mode != TrailConnectionMode.BLUETOOTH_DEVICE || !permissionRequestInFlight) return
        permissionRequestInFlight = false
        permissionState = permissionReader.current()
        permissionWasDenied = permissionState != NearbyDevicesPermissionState.GRANTED
        if (permissionState != NearbyDevicesPermissionState.GRANTED) stopServiceIfOwned()
        publishBluetooth()
    }

    override fun refreshPermissionState() {
        requireOwnerThread()
        if (!canMutate()) return
        val previous = permissionState
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        if (permissionState == NearbyDevicesPermissionState.GRANTED) permissionWasDenied = false
        if (
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            previous == NearbyDevicesPermissionState.GRANTED &&
            permissionState != NearbyDevicesPermissionState.GRANTED
        ) {
            if (bindingIsAttachment) detachServiceAttachment() else {
                activeBindingGeneration = 0L
                observationToken = null
                port?.refreshPermissionState()
                stopServiceIfOwned()
            }
        }
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) {
            publishBluetooth()
            recheckBoundBluetooth()
        }
    }

    override fun startBluetoothService() {
        requireOwnerThread()
        if (!canMutate() || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            retiringPendingAttachment) return
        if (serviceRequested) {
            if (!bindingIsAttachment || port != null) return
            retiringPendingAttachment = true
            try {
                // Retire the local pending request before lease cleanup can reenter this controller.
                serviceRequested = false
                serviceLaunchSubmitted = false
                serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
                serviceFailure = null
                unbindObservation()
            } finally {
                retiringPendingAttachment = false
            }
        }
        if (!canMutate() || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            serviceRequested || binding != null || port != null) return
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        val admission = ConnectedDeviceForegroundServicePolicy.admit(
            visibleUserAction = true,
            nearbyPermissionGranted = permissionState == NearbyDevicesPermissionState.GRANTED,
            notificationPermissionState = notificationPermissionState,
        )
        if (!admission.allowed) {
            serviceState = ConnectedDeviceServiceUiState.START_FAILED
            serviceFailure = admission.failure
            publishBluetooth()
            return
        }
        bindingRoute = BindingRoute.EXPLICIT_START
        serviceRequested = true
        serviceLaunchSubmitted = false
        serviceState = ConnectedDeviceServiceUiState.STARTING
        serviceFailure = null
        publishBluetooth()
        if (
            !canMutate() || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            !serviceRequested
        ) return
        // Presentation callbacks can change permission after the first visible-action admission.
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        if (permissionState != NearbyDevicesPermissionState.GRANTED) {
            serviceRequested = false
            serviceState = ConnectedDeviceServiceUiState.START_FAILED
            serviceFailure = ConnectedDeviceServiceStartFailure.NEARBY_PERMISSION_MISSING
            publishBluetooth()
            return
        }
        val failure = serviceConnector.startFromVisibleUserAction()
        if (failure != null) {
            serviceRequested = false
            serviceLaunchSubmitted = false
            serviceState = ConnectedDeviceServiceUiState.START_FAILED
            serviceFailure = failure
            publishBluetooth()
            return
        }
        serviceLaunchSubmitted = true
        // I-208: Connect starts the connection with background connection on; I-223 remembers that.
        saveBackgroundChoice(true)
        // D-309 (I-249): Connect is the person asking to connect again.
        endKeptDisconnect()
        bindToRequestedService()
    }

    /**
     * I-604: a service that kept running after Disconnect still holds that Disconnect itself, and clearing the saved
     * choice doesn't reach it. It is told to connect once it is bound again.
     */
    private fun endKeptDisconnect() {
        returningOwnerSuppressed = false
        if (runCatching { stayDisconnected.load() }.getOrDefault(false)) connectWhenConnected = true
        runCatching { stayDisconnected.save(false) }
    }

    override fun scanBluetoothDevices() = bluetoothOnly { it.scan() }
    override fun retryBluetoothDiscovery(): BluetoothRecoveryRefusal? {
        requireOwnerThread()
        return retryFromCurrentOwner().also { refusal ->
            if (refusal != null) runCatching { bluetoothRetryRefusalObserver(refusal) }
        }
    }

    private fun retryFromCurrentOwner(): BluetoothRecoveryRefusal? {
        if (!canMutate() || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE) {
            return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
        }
        if (permissionRequestInFlight) return BluetoothRecoveryRefusal.PERMISSION_PENDING
        if (permissionReader.current() != NearbyDevicesPermissionState.GRANTED) {
            refreshPermissionState()
            return BluetoothRecoveryRefusal.PERMISSION_REQUIRED
        }
        val current = currentRecoveryPort() ?: return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
        return current.retryDiscovery()
    }

    /**
     * I-207: with Bluetooth off at start the saved-device owner could not begin, so the app fell back
     * to setup. When Bluetooth comes back, look again for the saved device without a tap. A person's
     * Disconnect (or Set up later) still wins.
     */
    override fun onBluetoothTurnedOn() {
        requireOwnerThread()
        if (!canMutate() || !lifecycleActive || mode == TrailConnectionMode.LOCAL_TEST) return
        if (port != null) {
            recheckBoundBluetooth()
            return
        }
        if (binding != null || serviceRequested || retiringPendingAttachment || returningOwnerSuppressed ||
            permissionReader.current() != NearbyDevicesPermissionState.GRANTED
        ) return
        returningOwnerAttempted = false
        bindToRequestedService(BindingRoute.EXISTING)
    }

    /**
     * I-208: background connection on or off at any time while an owner is bound. On asks Android to
     * promote the same owner to the foreground (a visible user action); off leaves the foreground and
     * keeps the link only while MeshTrail is on screen. The owner's next state shows the result.
     */
    override fun setBackgroundConnection(on: Boolean): Boolean {
        requireOwnerThread()
        if (!canMutate() || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE) return false
        val current = currentRecoveryPort() ?: return false
        val shown = (state as? TrailAppUiState.BluetoothDevice)?.serviceState
        val changed = if (!on) {
            shown == ConnectedDeviceServiceUiState.BOUND_ONLY || (shown == ConnectedDeviceServiceUiState.RUNNING &&
                runCatching { current.stopBackgroundConnection() }.getOrDefault(false))
        } else when (shown) {
            ConnectedDeviceServiceUiState.RUNNING -> true
            ConnectedDeviceServiceUiState.BOUND_ONLY -> promoteToBackgroundConnection()
            else -> false
        }
        // I-223: remember the person's choice, so a restarted app or phone comes back the same way.
        if (changed) saveBackgroundChoice(on)
        return changed
    }

    /** Asks Android to promote the bound owner to the foreground; MeshTrail is on screen (a visible action). */
    private fun promoteToBackgroundConnection(): Boolean {
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        val admission = ConnectedDeviceForegroundServicePolicy.admit(
            visibleUserAction = true,
            nearbyPermissionGranted = permissionState == NearbyDevicesPermissionState.GRANTED,
            notificationPermissionState = notificationPermissionState,
        )
        return admission.allowed && serviceConnector.startFromVisibleUserAction() == null
    }

    private fun saveBackgroundChoice(on: Boolean) {
        runCatching { backgroundChoice.save(on) }
    }

    /**
     * I-223: the app came back on screen with its owner only bound (the service was stopped: Android, a
     * force-stop, an update). If the person left background connection on, turn it on again, once per time
     * on screen, so a later Off from the person is never undone.
     */
    private fun restoreSavedBackgroundConnection() {
        if (backgroundRestoreChecked || !lifecycleActive || mode != TrailConnectionMode.BLUETOOTH_DEVICE) return
        if ((state as? TrailAppUiState.BluetoothDevice)?.serviceState != ConnectedDeviceServiceUiState.BOUND_ONLY) {
            return
        }
        currentRecoveryPort() ?: return
        backgroundRestoreChecked = true
        if (runCatching { backgroundChoice.load() }.getOrDefault(false)) promoteToBackgroundConnection()
    }

    private fun currentRecoveryPort(): ConnectedDeviceSessionPort? =
        port?.takeIf { lifecycleActive && canMutate() && portGeneration > 0L &&
            currentPortGeneration(it) == portGeneration }

    private fun recheckBoundBluetooth() {
        if (!permissionRequestInFlight && permissionState == NearbyDevicesPermissionState.GRANTED) {
            currentRecoveryPort()?.refreshBluetoothPreflight()
        }
    }
    override fun refreshGroupConfirmation(): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.refreshGroupConfirmation() == true
    }

    override fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.confirmGroupConfirmation(offer) == true
    }

    override fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.cancelGroupConfirmation(offer) == true
    }

    override fun readRadioRegion(): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.readRadioRegion()==true }
    override fun writeRadioRegion(selectionId: Int): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.writeRadioRegion(selectionId)==true }
    override fun submitGroupNearby(action: V1GroupNearbyAction): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitGroupNearby(action) == true
    }
    override fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitBoardGroupAction(action) == true
    }
    override fun submitGroupText(groupId: ULong, text: String): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitGroupText(groupId, text) == true
    }
    override fun submitGroupQueue(action: V1GroupQueueAction): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitGroupQueue(action) == true
    }
    override fun deleteGroupChat(groupId: ULong): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.deleteGroupChat(groupId) == true
    }
    override fun submitDirectAction(action: V1DirectAction): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitDirectAction(action) == true
    }
    override fun submitServerChat(action: V1ServerChatAction): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitServerChat(action) == true
    }
    override fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE) return null
        val current = currentRecoveryPort() ?: return null
        val authority = current.directLocationAuthority(chat) ?: return null
        return V1GroupLocationAuthority(authority.binding, authority.board) {
            mode == TrailConnectionMode.BLUETOOTH_DEVICE && currentRecoveryPort() === current && authority.isCurrent()
        }
    }
    override fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE) return null
        val current = currentRecoveryPort() ?: return null
        val authority = current.groupLocationAuthority(group) ?: return null
        return V1GroupLocationAuthority(authority.binding, authority.board) {
            mode == TrailConnectionMode.BLUETOOTH_DEVICE && currentRecoveryPort() === current && authority.isCurrent()
        }
    }
    override fun readPublicProfile(): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.readPublicProfile()==true }
    override fun writePublicProfile(name: String, visible: Boolean): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.writePublicProfile(name,visible)==true }
    override fun savePersonName(name: String, visible: Boolean?): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.savePersonName(name,visible)==true }
    override fun readDeviceName(): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.readDeviceName()==true }
    override fun writeDeviceName(name: String): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.writeDeviceName(name)==true }
    override fun synchronizeDisplayTime(): Boolean { requireOwnerThread(); return canMutate() && mode==TrailConnectionMode.BLUETOOTH_DEVICE && port?.synchronizeDisplayTime()==true }
    override fun setDiagnosticsActive(active: Boolean) {
        requireOwnerThread()
        diagnosticsRequested = active && !closed
        val current = port ?: return
        // Turning it off is always safe; turning it on only reaches a Bluetooth device owner.
        if (!diagnosticsRequested || mode == TrailConnectionMode.BLUETOOTH_DEVICE) {
            runCatching { current.setDiagnosticsActive(diagnosticsRequested) }
        }
    }
    override fun selectBluetoothDevice(endpointToken: String) = bluetoothOnly { it.authorize(endpointToken) }
    override val disconnectedByPerson: Boolean
        get() = runCatching { stayDisconnected.load() && stayDisconnected.fromDevice() }.getOrDefault(false)
    override val searchStoppedByPerson: Boolean
        get() = runCatching {
            stayDisconnected.load() && !stayDisconnected.fromDevice() && stayDisconnected.stoppedSearch()
        }.getOrDefault(false)

    override fun connectSavedDevice() {
        requireOwnerThread()
        if (!canMutate()) return
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE && port != null) {
            returningOwnerSuppressed = false
            // Disconnect turned the saved choice off; the connection comes back the way it is shown.
            if ((state as? TrailAppUiState.BluetoothDevice)?.serviceState == ConnectedDeviceServiceUiState.RUNNING) {
                saveBackgroundChoice(true)
            }
            bluetoothOnly { it.connectSavedDevice() }
            return
        }
        // The app was restarted, or nothing holds the connection any more: start it, as Connect on the setup card does.
        chooseBluetoothDeviceMode()
        if (permissionState == NearbyDevicesPermissionState.GRANTED) startBluetoothService()
    }

    override fun addNewDevice() {
        requireOwnerThread()
        if (!canMutate()) return
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE && port != null) return scanBluetoothDevices()
        chooseBluetoothDeviceMode()
        if (permissionState != NearbyDevicesPermissionState.GRANTED) return
        scanWhenConnected = true
        startBluetoothService()
    }

    override fun disconnectBluetoothDevice() = bluetoothOnly {
        if ((state as? TrailAppUiState.BluetoothDevice)?.runtimeState is BleRuntimeState.Ready) {
            runCatching(disconnectConfirmed)
        }
        returningOwnerSuppressed = true
        connectWhenConnected = false
        // D-258: after Disconnect a phone restart must not reconnect by itself (D-257).
        saveBackgroundChoice(false)
        // D-309 (I-249): nor does reopening the app, until the person asks to connect.
        runCatching { stayDisconnected.save(true) }
        it.disconnect()
    }
    override fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitText(recipient, text) == true
    }

    override fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean {
        requireOwnerThread()
        return canMutate() && lifecycleActive && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.submitQuickStatus(recipient, status) == true
    }

    override fun submitBluetoothAction(request: CompanionActionRequest): Boolean {
        requireOwnerThread()
        return if (canMutate() && mode == TrailConnectionMode.BLUETOOTH_DEVICE) {
            port?.submitAction(request) == true
        } else {
            false
        }
    }
    override fun requestFactoryResetConfirmation(): Boolean {
        requireOwnerThread()
        return canMutate() && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.requestFactoryResetConfirmation() == true
    }
    override fun cancelFactoryResetConfirmation() = bluetoothOnly { it.cancelFactoryResetConfirmation() }
    override fun confirmFactoryReset(): Boolean {
        requireOwnerThread()
        return canMutate() && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.confirmFactoryReset() == true
    }
    override fun retryFactoryResetVerification(): Boolean {
        requireOwnerThread()
        return canMutate() && mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            port?.retryFactoryResetVerification() == true
    }

    override fun onLifecycleStart() {
        requireOwnerThread()
        if (closed) return
        if (deliveringObserver) {
            deferredLifecycleActive = true
            return
        }
        onLifecycleStartNow()
    }

    private fun onLifecycleStartNow() {
        lifecycleActive = true
        backgroundRestoreChecked = false
        refreshPermissionState()
        if (
            !closed && lifecycleActive && !retiringPendingAttachment &&
            mode != TrailConnectionMode.LOCAL_TEST && binding == null &&
            permissionState == NearbyDevicesPermissionState.GRANTED
        ) bindToRequestedService(BindingRoute.EXISTING)
    }

    override fun onLifecycleStop() {
        requireOwnerThread()
        if (closed) return
        if (deliveringObserver) {
            deferredLifecycleActive = false
            return
        }
        onLifecycleStopNow()
    }

    private fun onLifecycleStopNow() {
        cancelServiceOwnedFactoryResetConfirmation()
        lifecycleActive = false
        returningOwnerAttempted = false
        if (serviceRequested && !serviceLaunchSubmitted && !bindingIsAttachment) {
            serviceRequested = false
            serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
            serviceFailure = null
            if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
        }
        unbindObservation()
        serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
        serviceFailure = null
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
    }

    override fun close() {
        requireOwnerThread()
        if (closed) return
        if (deliveringObserver) {
            closeDeferred = true
            return
        }
        closeNow()
    }

    private fun closeNow() {
        if (closed) return
        closed = true
        cancelServiceOwnedFactoryResetConfirmation()
        observer = null
        localController?.observe(null)
        releaseLocalSession()
        unbindObservation()
        // Closing an Activity is observation cleanup only. The user-started service remains owner.
        serviceConnector.close()
    }

    private fun bindToRequestedService(route: BindingRoute = BindingRoute.EXPLICIT_START) {
        if (closed || !lifecycleActive || binding != null || activeBindingGeneration != 0L) return
        if (route == BindingRoute.EXPLICIT_START && !serviceRequested) return
        bindingRoute = route
        if (bindingIsAttachment) serviceRequested = true
        if (route == BindingRoute.RETURNING_OWNER) {
            returningOwnerAttempted = true
            returningOwnerFromModeChoice = mode == null
        }
        val nextGeneration = nextBindingGeneration()
        if (nextGeneration == null) {
            failServiceConnection()
            return
        }
        activeBindingGeneration = nextGeneration
        bindingSubmissionInFlight = true
        val next = try {
            val callback = { connection: ConnectedDeviceServiceConnection ->
                onServiceConnection(nextGeneration, connection)
            }
            when (route) {
                BindingRoute.EXPLICIT_START -> serviceConnector.bind(callback)
                BindingRoute.EXISTING -> serviceConnector.bindExisting(callback)
                BindingRoute.RETURNING_OWNER -> serviceConnector.bindForReturningOwner(callback)
            }
        } catch (_: Exception) {
            null
        } finally {
            bindingSubmissionInFlight = false
        }
        if (next == null) {
            if (activeBindingGeneration == nextGeneration) {
                if (route == BindingRoute.EXISTING) fallBackFromExistingAttachment()
                else failServiceConnection()
            }
        } else if (
            closed || !lifecycleActive || !serviceRequested ||
            activeBindingGeneration != nextGeneration || binding != null
        ) {
            closeObservationLease(next)
        } else {
            binding = next
            val deferred = deferredConnection
            deferredConnection = null
            if (deferred != null) onServiceConnection(deferred.first, deferred.second)
            else if (route == BindingRoute.EXISTING) armExistingAttachmentDeadline(nextGeneration, next)
        }
    }

    private fun armExistingAttachmentDeadline(
        generation: Long,
        expected: ConnectedDeviceServiceBinding,
    ) {
        fun stillWaiting() = !closed && lifecycleActive && serviceRequested &&
            bindingRoute == BindingRoute.EXISTING && activeBindingGeneration == generation &&
            binding === expected && port == null

        // Android may accept the noncreating bind without ever delivering a service callback.
        val lease = try {
            serviceStartupScheduler.schedule(EXISTING_ATTACHMENT_TIMEOUT_MILLIS) {
                requireOwnerThread()
                if (stillWaiting()) fallBackFromExistingAttachment()
            }
        } catch (_: Exception) {
            if (stillWaiting()) fallBackFromExistingAttachment()
            return
        }
        if (stillWaiting()) serviceStartupDeadline = lease else closeObservationLease(lease)
    }

    private fun fallBackFromExistingAttachment() {
        retiringPendingAttachment = true
        try {
            detachServiceAttachment()
        } finally {
            retiringPendingAttachment = false
        }
        if (!returningOwnerAttempted && !returningOwnerSuppressed &&
            mode != TrailConnectionMode.LOCAL_TEST &&
            permissionReader.current() == NearbyDevicesPermissionState.GRANTED
        ) bindToRequestedService(BindingRoute.RETURNING_OWNER)
    }

    private fun onServiceConnection(generation: Long, connection: ConnectedDeviceServiceConnection) {
        requireOwnerThread()
        if (
            closed || !lifecycleActive || generation != activeBindingGeneration || !serviceRequested ||
            mode == TrailConnectionMode.LOCAL_TEST
        ) return
        if (deliveringObserver || bindingSubmissionInFlight) {
            deferredConnection = generation to connection
            return
        }
        if (bindingRoute == BindingRoute.EXISTING) closeServiceStartupDeadline()
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        if (permissionState != NearbyDevicesPermissionState.GRANTED) {
            failServiceConnection()
            return
        }
        when (connection) {
            is ConnectedDeviceServiceConnection.Connected -> {
                val nextPort = connection.port
                val ownerGeneration = try {
                    val current = nextPort.generation
                    if (current == 0L && bindingRoute == BindingRoute.RETURNING_OWNER &&
                        nextPort.activateReturningOwner()
                    ) nextPort.generation else current
                } catch (_: Exception) {
                    failServiceConnection()
                    return
                }
                if (closed || !lifecycleActive || generation != activeBindingGeneration || !serviceRequested) return
                if (ownerGeneration < 0L || (bindingIsAttachment && ownerGeneration == 0L)) {
                    failServiceConnection()
                    return
                }
                releasePortObservation()
                port = nextPort
                portGeneration = ownerGeneration
                val token = Any()
                observationToken = token
                var admitted = false
                var pendingPublication = false
                val observation = try {
                    nextPort.observe {
                        if (!admitted) pendingPublication = true else {
                            onPortState(generation, nextPort, ownerGeneration, token)
                        }
                    }
                } catch (_: Exception) {
                    null
                }
                if (
                    observation == null || !isCurrentObservation(generation, nextPort, ownerGeneration, token) ||
                    permissionReader.current() != NearbyDevicesPermissionState.GRANTED ||
                    currentPortGeneration(nextPort) != ownerGeneration
                ) {
                    if (isCurrentObservation(generation, nextPort, ownerGeneration, token)) {
                        permissionState = permissionReader.current()
                        failServiceConnection()
                    }
                    closeObservationLease(observation)
                    return
                }
                portObservation = observation
                admitted = true
                mode = TrailConnectionMode.BLUETOOTH_DEVICE
                if (diagnosticsRequested) runCatching { nextPort.setDiagnosticsActive(true) }
                serviceState = if (ownerGeneration == 0L) ConnectedDeviceServiceUiState.STARTING
                    else ConnectedDeviceServiceUiState.RUNNING
                serviceFailure = null
                // Read current binder state only after the observation lease is accepted.
                if (pendingPublication || bindingRoute == BindingRoute.RETURNING_OWNER) {
                    onPortState(generation, nextPort, ownerGeneration, token)
                } else publishBluetooth()
                if (isCurrentObservation(generation, nextPort, ownerGeneration, token)) {
                    if (ownerGeneration == 0L) armServiceStartupDeadline(generation, nextPort)
                    else {
                        recheckBoundBluetooth()
                        restoreSavedBackgroundConnection()
                        val connect = connectWhenConnected
                        connectWhenConnected = false
                        if (scanWhenConnected) {
                            scanWhenConnected = false
                            bluetoothOnly { it.scan() }
                        } else if (connect) {
                            // Only an idle owner acts on it; a new one is already looking for the saved device.
                            bluetoothOnly { it.connectSavedDevice() }
                        }
                    }
                }
            }
            ConnectedDeviceServiceConnection.Disconnected -> failServiceConnection()
        }
    }

    private fun isCurrentObservation(
        bindingGeneration: Long,
        expectedPort: ConnectedDeviceSessionPort,
        ownerGeneration: Long,
        token: Any,
    ): Boolean = !closed && lifecycleActive && serviceRequested &&
        activeBindingGeneration == bindingGeneration && port === expectedPort &&
        portGeneration == ownerGeneration && observationToken === token

    private fun onPortState(
        bindingGeneration: Long,
        expectedPort: ConnectedDeviceSessionPort,
        ownerGeneration: Long,
        token: Any,
    ) {
        requireOwnerThread()
        if (!isCurrentObservation(bindingGeneration, expectedPort, ownerGeneration, token)) return
        permissionState = permissionReader.current()
        notificationPermissionState = notificationPermissionReader.current()
        if (permissionState != NearbyDevicesPermissionState.GRANTED) {
            failServiceConnection()
            return
        }
        if (currentPortGeneration(expectedPort) != ownerGeneration) {
            // A binder can acquire or replace its owner. Admit a fresh observation for that owner.
            onServiceConnection(bindingGeneration, ConnectedDeviceServiceConnection.Connected(expectedPort))
            return
        }
        if (bindingRoute == BindingRoute.RETURNING_OWNER) {
            val ownerState = try {
                expectedPort.state
            } catch (_: Exception) {
                failServiceConnection()
                return
            }
            // I-141: a saved-message recipient exists only after an earlier authenticated session
            // with the saved board. Keep that owner attached while the board is away so a message
            // can be saved as Waiting. Saving grants no send authority: the runtime still sends
            // only through a live, authenticated session bound to the same recipient.
            // The owner also stays attached while it will retry a saved board it has already found
            // in this run; otherwise leaving would destroy the bound owner and its retry.
            if (ownerState.runtimeState == BleRuntimeState.Idle && ownerState.textMessages.recipient == null &&
                !ownerState.savedBoardRetryPending
            ) {
                // The bounded D0 scan ended without an owner. First-time setup stays explicit.
                if (returningOwnerFromModeChoice) mode = null
                detachServiceAttachment()
                if (mode == null) publish(TrailAppUiState.ChooseMode)
                return
            }
        }
        publishBluetooth()
        if (isCurrentObservation(bindingGeneration, expectedPort, ownerGeneration, token)) {
            restoreSavedBackgroundConnection()
        }
    }

    private fun currentPortGeneration(expectedPort: ConnectedDeviceSessionPort): Long? = try {
        expectedPort.generation
    } catch (_: Exception) {
        null
    }

    private fun failServiceConnection() {
        if (bindingIsAttachment) {
            detachServiceAttachment()
            return
        }
        unbindObservation()
        serviceRequested = false
        serviceLaunchSubmitted = false
        serviceState = ConnectedDeviceServiceUiState.START_FAILED
        serviceFailure = ConnectedDeviceServiceStartFailure.SERVICE_UNAVAILABLE
        serviceConnector.stopService()
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
    }

    private fun detachServiceAttachment() {
        unbindObservation()
        serviceRequested = false
        serviceLaunchSubmitted = false
        serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
        serviceFailure = null
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
    }

    private fun stopServiceIfOwned(forceStop: Boolean = false) {
        val hadRequest = serviceRequested || binding != null || port != null
        activeBindingGeneration = 0L
        observationToken = null
        cancelServiceOwnedFactoryResetConfirmation()
        unbindObservation()
        serviceRequested = false
        serviceLaunchSubmitted = false
        serviceState = ConnectedDeviceServiceUiState.START_REQUIRED
        serviceFailure = null
        if (hadRequest || forceStop) serviceConnector.stopService()
    }

    private fun unbindObservation() {
        val oldBinding = binding
        binding = null
        activeBindingGeneration = 0L
        deferredConnection = null
        releasePortObservation()
        closeObservationLease(oldBinding)
    }

    private fun releasePortObservation() {
        val oldObservation = portObservation
        portObservation = null
        observationToken = null
        port = null
        portGeneration = 0L
        closeServiceStartupDeadline()
        closeObservationLease(oldObservation)
    }

    private fun closeObservationLease(lease: AutoCloseable?) {
        try {
            lease?.close()
        } catch (_: Exception) {
            // A retired observation has no service ownership or callback authority.
        }
    }

    private fun publishBluetooth() {
        val portState = try {
            port?.state
        } catch (_: Exception) {
            failServiceConnection()
            return
        }
        val runtime = portState?.runtimeState ?: BleRuntimeState.Idle
        val authorization = portState?.authorizationState ?: DeviceAuthorizationUiState.None
        publish(
            TrailAppUiState.BluetoothDevice(
                // Carry the service-owned message and group state through unchanged (same objects:
                // submitText checks the recipient by identity). Leaving them out showed empty
                // defaults, so Send text and quick statuses never enabled (I-139).
                quickStatus = portState?.quickStatus ?: V1QuickStatusState(),
                textMessages = portState?.textMessages ?: V1TextState(),
                groupRoster = portState?.groupRoster ?: V1BoardGroupState(),
                groupChat = portState?.groupChat ?: V1GroupChatState(),
                directChat = portState?.directChat ?: V1DirectChatState(),
                serverChat = portState?.serverChat ?: V1ServerChatState(),
                groupNearby = portState?.groupNearby ?: V1GroupNearbyState(),
                savedBoardRetryPending = portState?.savedBoardRetryPending == true,
                runtimeState = runtime,
                permissionState = permissionState,
                permissionRequestInFlight = permissionRequestInFlight,
                permissionWasDenied = permissionWasDenied,
                authorizationState = authorization,
                groupConfirmation = portState?.groupConfirmation ?: V1GroupConfirmationState.Unsupported,
                factoryResetConfirmationVisible = portState?.factoryResetConfirmationVisible == true,
                serviceState = if (serviceState == ConnectedDeviceServiceUiState.RUNNING &&
                    portState?.serviceState == ConnectedDeviceServiceUiState.BOUND_ONLY
                ) ConnectedDeviceServiceUiState.BOUND_ONLY else serviceState,
                notificationPermissionState = notificationPermissionState,
                serviceFailure = serviceFailure,
            ),
        )
    }

    private fun cancelServiceOwnedFactoryResetConfirmation() {
        try {
            port?.cancelFactoryResetConfirmation()
        } catch (_: Exception) {
            // The service-side freshness deadline still bounds authority if the in-process adapter fails.
        }
    }

    private fun onLocalState(next: CompanionUiState) {
        requireOwnerThread()
        if (!closed && mode == TrailConnectionMode.LOCAL_TEST) publish(TrailAppUiState.LocalTest(next))
    }

    private fun publish(next: TrailAppUiState) {
        state = next
        deliver(observer, next)
    }

    private fun deliver(observer: ((TrailAppUiState) -> Unit)?, next: TrailAppUiState) {
        if (observer == null || deliveringObserver) return
        deliveringObserver = true
        try {
            observer(next)
        } catch (_: Exception) {
            if (this.observer === observer) this.observer = null
        } finally {
            deliveringObserver = false
            drainDeferredLifecycle()
            val deferred = deferredConnection
            deferredConnection = null
            if (deferred != null && !closed) onServiceConnection(deferred.first, deferred.second)
        }
    }

    private fun releaseLocalSession() {
        val localController = localController ?: return
        when (localController.state) {
            is CompanionUiState.Connected -> localController.disconnect()
            is CompanionUiState.Selecting -> localController.cancelSelection()
            else -> Unit
        }
    }

    private inline fun localOnly(block: (CompanionAppController) -> Unit) {
        requireOwnerThread()
        val localController = localController ?: return
        if (canMutate() && mode == TrailConnectionMode.LOCAL_TEST) block(localController)
    }

    private inline fun bluetoothOnly(block: (ConnectedDeviceSessionPort) -> Unit) {
        requireOwnerThread()
        if (!canMutate() || mode != TrailConnectionMode.BLUETOOTH_DEVICE) return
        port?.let(block)
    }

    private fun canMutate(): Boolean = !closed && !deliveringObserver

    private fun armServiceStartupDeadline(
        bindingGeneration: Long,
        expectedPort: ConnectedDeviceSessionPort,
    ) {
        closeServiceStartupDeadline()
        val lease = try {
            serviceStartupScheduler.schedule(SERVICE_STARTUP_TIMEOUT_MILLIS) {
                requireOwnerThread()
                if (
                    !closed && serviceRequested && activeBindingGeneration == bindingGeneration &&
                    port === expectedPort && expectedPort.generation == 0L
                ) {
                    failServiceConnection()
                }
            }
        } catch (_: Exception) {
            failServiceConnection()
            return
        }
        if (
            !closed && serviceRequested && activeBindingGeneration == bindingGeneration &&
            port === expectedPort && expectedPort.generation == 0L
        ) {
            serviceStartupDeadline = lease
        } else {
            try {
                lease.close()
            } catch (_: Exception) {
                // The stale deadline owns no service authority.
            }
        }
    }

    private fun closeServiceStartupDeadline() {
        val deadline = serviceStartupDeadline
        serviceStartupDeadline = null
        try {
            deadline?.close()
        } catch (_: Exception) {
            // Binding generation is invalidated separately before stale callbacks can act.
        }
    }

    private fun drainDeferredLifecycle() {
        if (deliveringObserver || closed) return
        if (closeDeferred) {
            closeDeferred = false
            closeNow()
            return
        }
        if (deferredReturnToModeChoice) {
            deferredReturnToModeChoice = false
            returnToModeChoiceNow()
            return
        }
        when (val next = deferredLifecycleActive) {
            true -> {
                deferredLifecycleActive = null
                onLifecycleStartNow()
            }
            false -> {
                deferredLifecycleActive = null
                onLifecycleStopNow()
            }
            null -> Unit
        }
    }

    private fun nextBindingGeneration(): Long? {
        if (bindingGeneration == Long.MAX_VALUE) return null
        bindingGeneration += 1
        return bindingGeneration
    }

    private fun requireOwnerThread() {
        check(threadVerifier.isOwnerThread()) { "Trail Activity state must be used on its owner thread." }
    }

    private companion object {
        const val EXISTING_ATTACHMENT_TIMEOUT_MILLIS = 1_000L
        const val SERVICE_STARTUP_TIMEOUT_MILLIS = 10_000L
    }
}
