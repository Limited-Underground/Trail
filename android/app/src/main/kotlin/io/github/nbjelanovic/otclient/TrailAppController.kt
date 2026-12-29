package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import io.github.nbjelanovic.otprotocol.COMPANION_FACTORY_RESET_CAPABILITY

enum class TrailConnectionMode {
    LOCAL_TEST,
    BLUETOOTH_DEVICE,
}

enum class NearbyDevicesPermissionState {
    UNSUPPORTED,
    MISSING,
    GRANTED,
}

fun interface NearbyDevicesPermissionReader {
    fun current(): NearbyDevicesPermissionState
}

internal const val FACTORY_RESET_CONFIRMATION_FRESHNESS_MILLIS = 30_000L

sealed interface TrailAppUiState {
    data object ChooseMode : TrailAppUiState

    data class LocalTest(val companionState: CompanionUiState) : TrailAppUiState

    data class BluetoothDevice(
        val runtimeState: BleRuntimeState,
        val permissionState: NearbyDevicesPermissionState,
        val permissionRequestInFlight: Boolean,
        val permissionWasDenied: Boolean,
        val authorizationState: DeviceAuthorizationUiState,
        val groupConfirmation: V1GroupConfirmationState = V1GroupConfirmationState.Unsupported,
        val factoryResetConfirmationVisible: Boolean = false,
        val serviceState: ConnectedDeviceServiceUiState = ConnectedDeviceServiceUiState.START_REQUIRED,
        val notificationPermissionState: NotificationPermissionState = NotificationPermissionState.NOT_REQUIRED,
        val quickStatus: V1QuickStatusState = V1QuickStatusState(),
        val textMessages: V1TextState = V1TextState(),
        val serviceFailure: ConnectedDeviceServiceStartFailure? = null,
        val groupRoster: V1BoardGroupState = V1BoardGroupState(),
        /** Task 5: the group conversation the service keeps while the app runs. */
        val groupChat: V1GroupChatState = V1GroupChatState(),
        /** Task 6: chats outside a group, kept by the service while the app runs. */
        val directChat: V1DirectChatState = V1DirectChatState(),
        /** D-426: the chats with group servers; empty in a build without them. */
        val serverChat: V1ServerChatState = V1ServerChatState(),
        /** D-398: groups nearby and requests to join. */
        val groupNearby: V1GroupNearbyState = V1GroupNearbyState(),
        /** The saved board will be tried again by itself; presentation only, grants nothing. */
        val savedBoardRetryPending: Boolean = false,
    ) : TrailAppUiState
}

/**
 * Pure presentation owner for the explicit fake/Bluetooth mode boundary.
 * It never substitutes one transport for the other and releases the current mode before switching.
 */
class TrailAppController(
    private val localController: CompanionAppController,
    private val bluetoothRuntime: BleCompanionRuntime,
    private val permissionReader: NearbyDevicesPermissionReader,
    private val authorizationClient: DeviceAuthorizationClaimClient,
    private val authorizationScheduler: BleRuntimeScheduler,
    private val threadVerifier: BleRuntimeThreadVerifier = CreationThreadBleRuntimeVerifier(),
    private val bluetoothFacadeCloseable: AutoCloseable? = null,
    private val groupConfirmationAdapter: V1GroupConfirmationAdapter = DisabledV1GroupConfirmationAdapter,
    private val groupConfirmationClock: () -> Long = { System.nanoTime() / 1_000_000L },
) : TrailServiceController {
    override var state: TrailAppUiState = TrailAppUiState.ChooseMode
        private set

    private var mode: TrailConnectionMode? = null
    private var permissionState = permissionReader.current()
    private var permissionRequestInFlight = false
    private var permissionWasDenied = false
    private var observer: ((TrailAppUiState) -> Unit)? = null
    private var deliveringObserver = false
    private var closed = false
    private var deferredLifecycleActive: Boolean? = null
    private var closeDeferred = false
    private var groupConfirmationAuthority: V1GroupConfirmationAuthority? = null
    private var groupConfirmationSession: Pair<String, Long>? = null
    private var groupConfirmationCoordinator: V1GroupConfirmationCoordinator? = null
    private var groupConfirmationDeadline: BleReconnectLease? = null
    private var groupConfirmationOpening = false
    private var groupConfirmationSynchronizing = false
    private var groupConfirmationOperation = false
    private var groupConfirmationDeadlineArming = false
    private var deferredGroupConfirmationExpiry: V1GroupConfirmationAuthority? = null
    private var deferredGroupConfirmationChange: V1GroupConfirmationAuthority? = null
    private var authorizationState: DeviceAuthorizationUiState = DeviceAuthorizationUiState.None
    private var factoryResetConfirmation: FactoryResetConfirmationAuthority? = null
    private var factoryResetConfirmationDeadline: BleReconnectLease? = null
    private var factoryResetConfirmationGeneration = 0L
    private var deferredFactoryResetConfirmationExpiryGeneration: Long? = null
    private var authorizationGeneration = 0L
    private var activeAuthorizationGeneration = 0L
    private var authorizationClaimToken: String? = null
    private var authorizationLease: DeviceAuthorizationClaimLease? = null
    private var authorizationTimeoutLease: BleReconnectLease? = null
    private var authorizationCallbackArmed = false
    private val deferredAuthorizationEvents = ArrayDeque<DeviceAuthorizationClaimEvent>()
    private var deferredAuthorizationOverflow = false
    private var deferredAuthorizationInvalidResult = false
    private val deferredAuthorizationCallbacks = ArrayDeque<DeferredAuthorizationCallback>()

    private sealed interface DeferredAuthorizationCallback {
        data class Event(
            val generation: Long,
            val candidate: BleDiscoveredCompanion,
            val purpose: DeviceAuthorizationPurpose,
            val event: DeviceAuthorizationClaimEvent,
        ) : DeferredAuthorizationCallback

        data class Expired(
            val generation: Long,
            val purpose: DeviceAuthorizationPurpose,
        ) : DeferredAuthorizationCallback

        data class InvalidResult(
            val generation: Long,
            val purpose: DeviceAuthorizationPurpose,
        ) : DeferredAuthorizationCallback

        data class Overflow(
            val generation: Long,
            val purpose: DeviceAuthorizationPurpose,
        ) : DeferredAuthorizationCallback
    }

    private data class FactoryResetConfirmationAuthority(
        val endpointToken: String,
        val sessionNonce: Long,
        val generation: Long,
    )

    init {
        requireOwnerThread()
        localController.observe(::onLocalState)
        bluetoothRuntime.observe(::onBluetoothState)
        // An injected runtime cannot carry an earlier scan or selected session into this owner.
        bluetoothRuntime.disconnect()
    }

    override fun observe(observer: ((TrailAppUiState) -> Unit)?) {
        requireOwnerThread()
        if (deliveringObserver || closed) return
        this.observer = observer
        deliver(observer, state)
    }

    override fun chooseLocalTestMode() {
        requireOwnerThread()
        if (!canMutate()) return
        clearFactoryResetConfirmation()
        mode = TrailConnectionMode.LOCAL_TEST
        permissionRequestInFlight = false
        releaseAuthorization(DeviceAuthorizationUiState.None)
        bluetoothRuntime.disconnect()
        publish(TrailAppUiState.LocalTest(localController.state))
    }

    override fun chooseBluetoothDeviceMode() {
        requireOwnerThread()
        if (!canMutate()) return
        clearFactoryResetConfirmation()
        mode = TrailConnectionMode.BLUETOOTH_DEVICE
        releaseLocalSession()
        releaseAuthorization(DeviceAuthorizationUiState.None)
        bluetoothRuntime.disconnect()
        refreshPermissionState()
        publishBluetooth()
    }

    override fun returnToModeChoice() {
        requireOwnerThread()
        if (!canMutate()) return
        clearFactoryResetConfirmation()
        mode = null
        permissionRequestInFlight = false
        releaseLocalSession()
        releaseAuthorization(DeviceAuthorizationUiState.None)
        bluetoothRuntime.disconnect()
        publish(TrailAppUiState.ChooseMode)
    }

    override fun chooseLocalDevice() {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.chooseDevice()
    }

    override fun cancelLocalSelection() {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.cancelSelection()
    }

    override fun connectLocalDevice(endpointToken: String) {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.connect(endpointToken)
    }

    override fun disconnectLocalDevice() {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.disconnect()
    }

    override fun retryLocalSelection() {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.retrySelection()
    }

    override fun submitLocalAction(request: CompanionActionRequest) {
        requireOwnerThread()
        if (mode == TrailConnectionMode.LOCAL_TEST && canMutate()) localController.submitAction(request)
    }

    override fun beginNearbyDevicesPermissionRequest(): Boolean {
        requireOwnerThread()
        if (
            mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            !canMutate() ||
            permissionRequestInFlight ||
            permissionReader.current() != NearbyDevicesPermissionState.MISSING
        ) return false
        permissionState = NearbyDevicesPermissionState.MISSING
        permissionRequestInFlight = true
        publishBluetooth()
        return true
    }

    /** Re-reads platform authority; callback result maps are never treated as the permission source of truth. */
    override fun onNearbyDevicesPermissionResult() {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate() || !permissionRequestInFlight) return
        permissionRequestInFlight = false
        val current = permissionReader.current()
        permissionWasDenied = current != NearbyDevicesPermissionState.GRANTED
        permissionState = current
        if (current != NearbyDevicesPermissionState.GRANTED) {
            expirePendingAuthorization()
            bluetoothRuntime.disconnect()
        }
        publishBluetooth()
    }

    /** Used after returning from system settings and when the Activity resumes. */
    override fun refreshPermissionState() {
        requireOwnerThread()
        if (!canMutate()) return
        val current = permissionReader.current()
        val previous = permissionState
        permissionState = current
        if (
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            previous == NearbyDevicesPermissionState.GRANTED &&
            current != NearbyDevicesPermissionState.GRANTED
        ) {
            expirePendingAuthorization()
            bluetoothRuntime.disconnect()
        }
        if (current == NearbyDevicesPermissionState.GRANTED) permissionWasDenied = false
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
    }

    override fun startBluetoothService() = Unit

    override fun scanBluetoothDevices() {
        requireOwnerThread()
        if (
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            canMutate() &&
            !permissionRequestInFlight &&
            permissionState == NearbyDevicesPermissionState.GRANTED
        ) {
            releaseAuthorization(DeviceAuthorizationUiState.None)
            bluetoothRuntime.requestScan()
        }
    }

    override fun refreshBluetoothPreflight() {
        requireOwnerThread()
        if (bluetoothRuntime.state !is BleRuntimeState.Blocked || bluetoothRecoveryRefusal() != null) return
        bluetoothRuntime.refreshBluetoothPreflight()
    }

    override fun retryBluetoothDiscovery(): BluetoothRecoveryRefusal? {
        requireOwnerThread()
        bluetoothRecoveryRefusal()?.let { return it }
        return bluetoothRuntime.retryDiscovery()
    }

    private fun bluetoothRecoveryRefusal(): BluetoothRecoveryRefusal? {
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) {
            return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
        }
        if (permissionRequestInFlight) return BluetoothRecoveryRefusal.PERMISSION_PENDING
        refreshPermissionState()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) {
            return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
        }
        if (permissionRequestInFlight) return BluetoothRecoveryRefusal.PERMISSION_PENDING
        return if (permissionState == NearbyDevicesPermissionState.GRANTED) null
        else BluetoothRecoveryRefusal.PERMISSION_REQUIRED
    }

    override fun selectBluetoothDevice(endpointToken: String) {
        requireOwnerThread()
        beginDeviceAuthorization(endpointToken, DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE)
    }

    override fun disconnectBluetoothDevice() {
        requireOwnerThread()
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate()) {
            clearFactoryResetConfirmation()
            releaseAuthorization(DeviceAuthorizationUiState.None)
            // D-309 (I-249): the person's Disconnect is remembered until they ask to connect.
            bluetoothRuntime.disconnectAndStay()
        }
    }

    override fun connectSavedDevice() {
        requireOwnerThread()
        if (
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            canMutate() &&
            !permissionRequestInFlight &&
            permissionState == NearbyDevicesPermissionState.GRANTED
        ) {
            releaseAuthorization(DeviceAuthorizationUiState.None)
            bluetoothRuntime.connectSavedBoard()
        }
    }

    override fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitText(recipient, text)
    }

    override fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitQuickStatus(recipient, status)
    }

    override fun submitBluetoothAction(request: CompanionActionRequest): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitAction(request)
    }
    override fun readRadioRegion(): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.readRadioRegion() }
    override fun writeRadioRegion(selectionId: Int): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.writeRadioRegion(selectionId) }
    override fun submitGroupNearby(action: V1GroupNearbyAction): Boolean {
        requireOwnerThread()
        val accepted = mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitGroupNearby(action)
        // One that waits for the lane, or needs no question, changes only what the phone shows.
        if (accepted && action != V1GroupNearbyAction.Poll) publishBluetooth()
        return accepted
    }
    override fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitBoardGroupAction(action)
    }
    override fun submitGroupText(groupId: ULong, text: String): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitGroupText(groupId, text)
    }
    override fun submitGroupQueue(action: V1GroupQueueAction): Boolean {
        requireOwnerThread()
        val done = mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitGroupQueue(action)
        // Only the phone's own record may have changed; no runtime state change carries it.
        if (done) publishBluetooth()
        return done
    }
    override fun deleteGroupChat(groupId: ULong): Boolean {
        requireOwnerThread()
        val deleted = mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.deleteGroupChat(groupId)
        // Only the phone's own record changed; no runtime state change carries it.
        if (deleted) publishBluetooth()
        return deleted
    }
    override fun submitDirectAction(action: V1DirectAction): Boolean {
        requireOwnerThread()
        val accepted = mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitDirectAction(action)
        // I-442: a text kept while the device is off changes the chat with no runtime state change to carry it.
        if (accepted && (action is V1DirectAction.Send || action is V1DirectAction.EditQueued ||
                action is V1DirectAction.DeleteQueued) && bluetoothRuntime.state !is BleRuntimeState.Ready) publishBluetooth()
        return accepted
    }
    override fun submitServerChat(action: V1ServerChatAction): Boolean {
        requireOwnerThread()
        val accepted = mode == TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.submitServerChat(action)
        // A choice kept on the phone changes the chat with no runtime state change to carry it.
        if (accepted) publishBluetooth()
        return accepted
    }
    override fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) return null
        return bluetoothRuntime.directLocationAuthority(chat)
    }
    override fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) return null
        return bluetoothRuntime.groupLocationAuthority(group)
    }
    override fun readPublicProfile(): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.readPublicProfile() }
    override fun writePublicProfile(name: String, visible: Boolean): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.writePublicProfile(name,visible) }
    override fun savePersonName(name: String, visible: Boolean?): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.savePersonName(name,visible) }
    override fun readDeviceName(): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.readDeviceName() }
    override fun writeDeviceName(name: String): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.writeDeviceName(name) }
    override fun synchronizeDisplayTime(): Boolean { requireOwnerThread(); return mode==TrailConnectionMode.BLUETOOTH_DEVICE && canMutate() && bluetoothRuntime.synchronizeDisplayTime() }

    override fun refreshGroupConfirmation(): Boolean = groupConfirmationCommand { it.refresh() }
    override fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean =
        groupConfirmationCommand { it.confirm(offer) }
    override fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean =
        groupConfirmationCommand { it.cancel(offer) }

    private fun groupConfirmationCommand(action: (V1GroupConfirmationCoordinator) -> Boolean): Boolean {
        requireOwnerThread()
        if (!canMutate() || mode != TrailConnectionMode.BLUETOOTH_DEVICE) return false
        if (groupConfirmationOpening || groupConfirmationSynchronizing || groupConfirmationOperation) {
            if (groupConfirmationOpening || groupConfirmationSynchronizing) groupConfirmationAuthority = null
            groupConfirmationCoordinator?.close()
            return false
        }
        groupConfirmationOperation = true
        try {
            synchronizeGroupConfirmation()
            val coordinator = groupConfirmationCoordinator ?: return false
            val submitted = action(coordinator)
            scheduleGroupConfirmationExpiry()
            publishBluetooth()
            return submitted && groupConfirmationCoordinator === coordinator && !closed
        } finally {
            groupConfirmationOperation = false
            drainGroupConfirmationChanges()
        }
    }

    private fun currentGroupConfirmationAuthority(): V1GroupConfirmationAuthority? {
        val ready = bluetoothRuntime.state as? BleRuntimeState.Ready ?: return null
        val permission = try { permissionReader.current() } catch (_: Exception) { return null }
        if (closed || mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            permission != NearbyDevicesPermissionState.GRANTED ||
            factoryResetConfirmation != null ||
            groupConfirmationSession != Pair(ready.session.companion.endpointToken, ready.session.sessionNonce)) return null
        return groupConfirmationAuthority
    }

    private fun synchronizeGroupConfirmation(runtimeState: BleRuntimeState = bluetoothRuntime.state) {
        if (groupConfirmationSynchronizing) return
        groupConfirmationSynchronizing = true
        try { synchronizeGroupConfirmationNow(runtimeState) }
        finally { groupConfirmationSynchronizing = false; drainGroupConfirmationChanges() }
    }

    private fun synchronizeGroupConfirmationNow(runtimeState: BleRuntimeState) {
        val ready = runtimeState as? BleRuntimeState.Ready
        if (closed || mode != TrailConnectionMode.BLUETOOTH_DEVICE || ready == null ||
            permissionState != NearbyDevicesPermissionState.GRANTED) {
            clearGroupConfirmation()
            return
        }
        if (factoryResetConfirmation != null) {
            clearGroupConfirmation(retainSession = true)
            return
        }
        val session = Pair(ready.session.companion.endpointToken, ready.session.sessionNonce)
        // Preserve even a disabled/terminal adapter for this session: refresh never reopens it.
        if (groupConfirmationSession == session) return
        clearGroupConfirmation()
        val authority = V1GroupConfirmationAuthority()
        groupConfirmationSession = session
        groupConfirmationAuthority = authority
        groupConfirmationOpening = true
        val source = try { groupConfirmationAdapter.open(authority) } catch (_: Exception) { null }
        finally { groupConfirmationOpening = false }
        if (source == null) return
        if (currentGroupConfirmationAuthority() !== authority) {
            try { source.close() } catch (_: Exception) { /* The old lease remains unusable. */ }
            return
        }
        groupConfirmationCoordinator = V1GroupConfirmationCoordinator(
            authority, source, ::currentGroupConfirmationAuthority, groupConfirmationClock,
        )
        source.setChangedObserver { onGroupConfirmationChanged(authority) }
    }

    private fun onGroupConfirmationChanged(authority: V1GroupConfirmationAuthority) {
        requireOwnerThread()
        if (closed || groupConfirmationAuthority !== authority) return
        deferredGroupConfirmationChange = authority
        drainGroupConfirmationChanges()
    }

    private fun drainGroupConfirmationChanges() {
        if (closed || deliveringObserver || groupConfirmationOperation || groupConfirmationOpening ||
            groupConfirmationSynchronizing) return
        val authority = deferredGroupConfirmationChange ?: return
        deferredGroupConfirmationChange = null
        if (groupConfirmationAuthority === authority) refreshGroupConfirmation()
    }

    private fun scheduleGroupConfirmationExpiry() {
        clearGroupConfirmationDeadline()
        val coordinator = groupConfirmationCoordinator ?: return
        if (!coordinator.checkFreshness()) return
        val remaining = coordinator.remainingMillis() ?: return
        val authority = groupConfirmationAuthority ?: return
        groupConfirmationDeadlineArming = true
        val lease = try {
            authorizationScheduler.schedule(remaining) {
                onGroupConfirmationExpired(authority)
            }
        } catch (_: Exception) {
            coordinator.close()
            return
        } finally { groupConfirmationDeadlineArming = false }
        if (groupConfirmationCoordinator === coordinator && groupConfirmationAuthority === authority &&
            coordinator.deadlineMillis != null && !closed) {
            groupConfirmationDeadline = lease
        } else {
            try { lease.close() } catch (_: Exception) { /* Exact authority was already invalidated. */ }
        }
    }

    private fun onGroupConfirmationExpired(authority: V1GroupConfirmationAuthority) {
        requireOwnerThread()
        if (closed || groupConfirmationAuthority !== authority) return
        if (groupConfirmationDeadlineArming) {
            groupConfirmationCoordinator?.close()
            return
        }
        if (deliveringObserver) {
            deferredGroupConfirmationExpiry = authority
            return
        }
        groupConfirmationCoordinator?.checkFreshness()
        scheduleGroupConfirmationExpiry()
        publishBluetooth()
    }

    private fun clearGroupConfirmationDeadline() {
        val lease = groupConfirmationDeadline
        groupConfirmationDeadline = null
        deferredGroupConfirmationExpiry = null
        try { lease?.close() } catch (_: Exception) { /* Timer failure cannot restore an offer. */ }
    }

    private fun clearGroupConfirmation(retainSession: Boolean = false) {
        val alreadySynchronizing = groupConfirmationSynchronizing
        groupConfirmationSynchronizing = true
        val coordinator = groupConfirmationCoordinator
        groupConfirmationCoordinator = null
        groupConfirmationAuthority = null
        deferredGroupConfirmationChange = null
        if (!retainSession) groupConfirmationSession = null
        try {
            clearGroupConfirmationDeadline()
            coordinator?.close()
        } finally { groupConfirmationSynchronizing = alreadySynchronizing }
    }

    override fun requestFactoryResetConfirmation(): Boolean {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) return false
        val ready = bluetoothRuntime.state as? BleRuntimeState.Ready ?: return false
        if ((ready.session.protocolInfo.capabilities and COMPANION_FACTORY_RESET_CAPABILITY) == 0) return false
        clearGroupConfirmation(retainSession = true)
        clearFactoryResetConfirmation()
        val generation = nextFactoryResetConfirmationGeneration() ?: run {
            publishBluetooth()
            return false
        }
        factoryResetConfirmation = FactoryResetConfirmationAuthority(
            ready.session.companion.endpointToken,
            ready.session.sessionNonce,
            generation,
        )
        val deadline = try {
            authorizationScheduler.schedule(FACTORY_RESET_CONFIRMATION_FRESHNESS_MILLIS) {
                onFactoryResetConfirmationExpired(generation)
            }
        } catch (_: Exception) {
            clearFactoryResetConfirmation()
            publishBluetooth()
            return false
        }
        if (!closed && factoryResetConfirmation?.generation == generation) {
            factoryResetConfirmationDeadline = deadline
        } else {
            try {
                deadline.close()
            } catch (_: Exception) {
                // The returned timer has no authority even if adapter cleanup reports failure.
            }
            return false
        }
        publishBluetooth()
        return true
    }

    override fun cancelFactoryResetConfirmation() {
        requireOwnerThread()
        if (!canMutate() || factoryResetConfirmation == null) return
        clearFactoryResetConfirmation()
        publishBluetooth()
    }

    override fun confirmFactoryReset(): Boolean {
        requireOwnerThread()
        if (mode != TrailConnectionMode.BLUETOOTH_DEVICE || !canMutate()) return false
        val confirmation = factoryResetConfirmation ?: return false
        val ready = bluetoothRuntime.state as? BleRuntimeState.Ready
        val stillExactSession =
            ready?.session?.companion?.endpointToken == confirmation.endpointToken &&
                ready.session.sessionNonce == confirmation.sessionNonce
        clearFactoryResetConfirmation()
        if (!stillExactSession) {
            publishBluetooth()
            return false
        }
        val submitted = bluetoothRuntime.submitFactoryReset()
        if (!submitted) publishBluetooth()
        return submitted
    }

    override fun retryFactoryResetVerification(): Boolean {
        requireOwnerThread()
        return mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            canMutate() &&
            bluetoothRuntime.retryFactoryResetVerification()
    }

    override fun setStatusRefreshForeground(foreground: Boolean) {
        requireOwnerThread()
        bluetoothRuntime.setStatusRefreshForeground(foreground)
    }

    override fun setDiagnosticsActive(active: Boolean) {
        requireOwnerThread()
        bluetoothRuntime.setDiagnosticsActive(active)
    }

    override fun onLifecycleStart() {
        requireOwnerThread()
        if (closed) return
        if (deliveringObserver) {
            deferredLifecycleActive = true
        } else {
            bluetoothRuntime.onLifecycleStart()
        }
    }

    override fun onLifecycleStop() {
        requireOwnerThread()
        if (closed) return
        if (deliveringObserver) {
            deferredLifecycleActive = false
        } else {
            clearFactoryResetConfirmation()
            expirePendingAuthorization()
            bluetoothRuntime.onLifecycleStop()
        }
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
        mode = null
        permissionRequestInFlight = false
        deferredLifecycleActive = null
        closeDeferred = false
        clearGroupConfirmation()
        clearFactoryResetConfirmation()
        releaseLocalSession()
        releaseAuthorization(DeviceAuthorizationUiState.None)
        localController.observe(null)
        bluetoothRuntime.observe(null)
        observer = null
        bluetoothRuntime.close()
        bluetoothFacadeCloseable?.close()
    }

    private fun onLocalState(next: CompanionUiState) {
        requireOwnerThread()
        if (!closed && mode == TrailConnectionMode.LOCAL_TEST) publish(TrailAppUiState.LocalTest(next))
    }

    private fun onBluetoothState(next: BleRuntimeState) {
        requireOwnerThread()
        synchronizeGroupConfirmation(next)
        factoryResetConfirmation?.let { confirmation ->
            val ready = next as? BleRuntimeState.Ready
            if (
                ready?.session?.companion?.endpointToken != confirmation.endpointToken ||
                ready.session.sessionNonce != confirmation.sessionNonce
            ) {
                clearFactoryResetConfirmation()
            }
        }
        if (!closed && mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth(next)
    }

    private fun publishBluetooth(runtimeState: BleRuntimeState = bluetoothRuntime.state) {
        synchronizeGroupConfirmation(runtimeState)
        publish(
            TrailAppUiState.BluetoothDevice(
                quickStatus = bluetoothRuntime.quickStatusState(),
                textMessages = bluetoothRuntime.textState(),
                runtimeState = runtimeState,
                permissionState = permissionState,
                permissionRequestInFlight = permissionRequestInFlight,
                permissionWasDenied = permissionWasDenied,
                authorizationState = authorizationState,
                factoryResetConfirmationVisible = factoryResetConfirmation != null,
                groupConfirmation = groupConfirmationCoordinator?.state ?: V1GroupConfirmationState.Unsupported,
                groupRoster = bluetoothRuntime.boardGroupState(),
                groupChat = bluetoothRuntime.groupChatState(),
                directChat = bluetoothRuntime.directChatState(),
                serverChat = bluetoothRuntime.serverChatState(),
                groupNearby = bluetoothRuntime.groupNearbyState(),
                savedBoardRetryPending = bluetoothRuntime.savedBoardRetryPending,
            ),
        )
    }

    private fun releaseLocalSession() {
        when (localController.state) {
            is CompanionUiState.Connected -> localController.disconnect()
            is CompanionUiState.Selecting -> localController.cancelSelection()
            else -> Unit
        }
    }

    private fun publish(next: TrailAppUiState) {
        state = next
        val currentObserver = observer ?: return
        deliver(currentObserver, next)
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
            drainDeferredAuthorizationCallbacks()
            drainDeferredFactoryResetConfirmationExpiry()
            val groupExpiry = deferredGroupConfirmationExpiry
            deferredGroupConfirmationExpiry = null
            if (groupExpiry != null) onGroupConfirmationExpired(groupExpiry)
            drainGroupConfirmationChanges()
        }
    }

    private fun canMutate(): Boolean = !closed && !deliveringObserver

    private fun requireOwnerThread() {
        check(threadVerifier.isOwnerThread()) { "Trail app state must be used on its owner thread." }
    }

    private fun drainDeferredLifecycle() {
        if (deliveringObserver || closed) return
        if (closeDeferred) {
            closeNow()
            return
        }
        val requestedLifecycleState = deferredLifecycleActive
        deferredLifecycleActive = null
        when (requestedLifecycleState) {
            true -> bluetoothRuntime.onLifecycleStart()
            false -> {
                clearFactoryResetConfirmation()
                expirePendingAuthorization()
                bluetoothRuntime.onLifecycleStop()
            }
            null -> Unit
        }
    }

    private fun nextFactoryResetConfirmationGeneration(): Long? {
        if (factoryResetConfirmationGeneration == Long.MAX_VALUE) return null
        factoryResetConfirmationGeneration += 1
        return factoryResetConfirmationGeneration
    }

    private fun onFactoryResetConfirmationExpired(generation: Long) {
        requireOwnerThread()
        if (closed || factoryResetConfirmation?.generation != generation) return
        if (deliveringObserver) {
            deferredFactoryResetConfirmationExpiryGeneration = generation
            return
        }
        clearFactoryResetConfirmation()
        if (mode == TrailConnectionMode.BLUETOOTH_DEVICE) publishBluetooth()
    }

    private fun drainDeferredFactoryResetConfirmationExpiry() {
        if (deliveringObserver || closed) return
        val generation = deferredFactoryResetConfirmationExpiryGeneration ?: return
        deferredFactoryResetConfirmationExpiryGeneration = null
        onFactoryResetConfirmationExpired(generation)
    }

    private fun clearFactoryResetConfirmation() {
        factoryResetConfirmation = null
        deferredFactoryResetConfirmationExpiryGeneration = null
        val deadline = factoryResetConfirmationDeadline
        factoryResetConfirmationDeadline = null
        try {
            deadline?.close()
        } catch (_: Exception) {
            // Local reset authority is already invalidated before timer cleanup is attempted.
        }
    }

    private fun beginDeviceAuthorization(endpointToken: String, purpose: DeviceAuthorizationPurpose) {
        if (
            mode != TrailConnectionMode.BLUETOOTH_DEVICE ||
            !canMutate() ||
            permissionState != NearbyDevicesPermissionState.GRANTED
        ) return
        val candidate = bluetoothRuntime.beginAuthorization(endpointToken) ?: return
        releaseAuthorization(DeviceAuthorizationUiState.None, endRuntimeAuthorization = false)
        val generation = nextAuthorizationGeneration()
        if (generation == null) {
            bluetoothRuntime.authorizationEnded()
            authorizationState = DeviceAuthorizationUiState.Unavailable(purpose)
            publishBluetooth()
            return
        }
        activeAuthorizationGeneration = generation
        authorizationState = DeviceAuthorizationUiState.Starting(candidate, purpose)
        authorizationCallbackArmed = false
        deferredAuthorizationEvents.clear()
        deferredAuthorizationOverflow = false
        deferredAuthorizationInvalidResult = false
        publishBluetooth()
        if (!canContinueAuthorizationStart(generation, candidate, purpose)) return
        val lease = try {
            authorizationClient.createClaim(candidate.endpointToken, purpose) { event ->
                onAuthorizationEvent(generation, candidate, purpose, event)
            }
        } catch (_: Exception) {
            null
        }
        if (lease == null) {
            finishAuthorizationUnavailable(purpose)
            return
        }
        if (!canContinueAuthorizationStart(generation, candidate, purpose)) {
            try {
                lease.close()
            } catch (_: Exception) {
                // The injected adapter cannot retain controller authority by failing cleanup.
            }
            return
        }
        authorizationLease = lease
        val started = try {
            lease.start()
        } catch (_: Exception) {
            false
        }
        if (!started) {
            finishAuthorizationUnavailable(purpose)
            return
        }
        if (deferredAuthorizationOverflow || deferredAuthorizationInvalidResult) {
            finishAuthorizationInvalidResult(purpose)
            return
        }
        if (!canRetainAuthorizationCallback(generation, candidate, purpose)) {
            finishAuthorizationLease()
            return
        }
        authorizationCallbackArmed = true
        while (deferredAuthorizationEvents.isNotEmpty() && activeAuthorizationGeneration == generation) {
            processAuthorizationEvent(generation, candidate, purpose, deferredAuthorizationEvents.removeFirst())
        }
    }

    private fun onAuthorizationEvent(
        generation: Long,
        candidate: BleDiscoveredCompanion,
        purpose: DeviceAuthorizationPurpose,
        event: DeviceAuthorizationClaimEvent,
    ) {
        requireOwnerThread()
        if (closed || generation != activeAuthorizationGeneration) return
        if (!validAuthorizationToken(event.claimToken)) {
            if (deliveringObserver) {
                deferAuthorizationCallback(
                    DeferredAuthorizationCallback.InvalidResult(generation, purpose),
                    generation,
                    purpose,
                )
            } else if (!authorizationCallbackArmed) {
                deferredAuthorizationInvalidResult = true
            } else {
                finishAuthorizationInvalidResult(purpose)
            }
            return
        }
        if (deliveringObserver) {
            deferAuthorizationCallback(
                DeferredAuthorizationCallback.Event(generation, candidate, purpose, event),
                generation,
                purpose,
            )
            return
        }
        if (!authorizationCallbackArmed) {
            if (deferredAuthorizationEvents.size >= 4) {
                deferredAuthorizationOverflow = true
            } else {
                deferredAuthorizationEvents.addLast(event)
            }
            return
        }
        processAuthorizationEvent(generation, candidate, purpose, event)
    }

    private fun processAuthorizationEvent(
        generation: Long,
        candidate: BleDiscoveredCompanion,
        purpose: DeviceAuthorizationPurpose,
        event: DeviceAuthorizationClaimEvent,
    ) {
        if (closed || mode != TrailConnectionMode.BLUETOOTH_DEVICE || generation != activeAuthorizationGeneration) return
        when (event) {
            is DeviceAuthorizationClaimEvent.Pending -> {
                val token = event.claimToken
                val current = authorizationState
                if (!validAuthorizationToken(token)) {
                    finishAuthorizationInvalidResult(purpose)
                } else if (current is DeviceAuthorizationUiState.Starting) {
                    authorizationClaimToken = token
                    authorizationState = DeviceAuthorizationUiState.Pending(candidate, purpose)
                    if (
                        !closed &&
                        activeAuthorizationGeneration == generation &&
                        authorizationState is DeviceAuthorizationUiState.Pending
                    ) {
                        armAuthorizationTimeout(generation, purpose)
                    }
                    if (
                        !closed &&
                        activeAuthorizationGeneration == generation &&
                        authorizationState is DeviceAuthorizationUiState.Pending
                    ) {
                        publishBluetooth()
                    }
                } else if (current !is DeviceAuthorizationUiState.Pending || authorizationClaimToken != token) {
                    finishAuthorizationInvalidResult(purpose)
                }
            }
            is DeviceAuthorizationClaimEvent.Accepted -> {
                if (
                    purpose != DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE ||
                    !matchesActiveAuthorizationToken(event.claimToken)
                ) {
                    finishAuthorizationInvalidResult(purpose)
                    return
                }
                finishAuthorizationLease()
                authorizationState = DeviceAuthorizationUiState.Accepted(candidate, purpose)
                if (!bluetoothRuntime.authorizationAccepted(candidate.endpointToken)) publishBluetooth()
            }
            is DeviceAuthorizationClaimEvent.Denied -> {
                if (!matchesActiveAuthorizationToken(event.claimToken)) {
                    finishAuthorizationInvalidResult(purpose)
                    return
                }
                finishAuthorizationDenied(purpose)
            }
            is DeviceAuthorizationClaimEvent.Unavailable -> {
                if (authorizationState !is DeviceAuthorizationUiState.Starting) {
                    finishAuthorizationInvalidResult(purpose)
                } else {
                    finishAuthorizationLease()
                    authorizationState = DeviceAuthorizationUiState.Unavailable(purpose)
                    bluetoothRuntime.authorizationEnded()
                    publishBluetooth()
                }
            }
            is DeviceAuthorizationClaimEvent.Unsupported -> {
                if (authorizationState !is DeviceAuthorizationUiState.Starting) {
                    finishAuthorizationInvalidResult(purpose)
                } else {
                    finishAuthorizationLease()
                    authorizationState = DeviceAuthorizationUiState.Unsupported(purpose)
                    bluetoothRuntime.authorizationEnded()
                    publishBluetooth()
                }
            }
            is DeviceAuthorizationClaimEvent.AuthorityUnknown -> {
                if (!matchesActiveAuthorizationToken(event.claimToken)) {
                    finishAuthorizationInvalidResult(purpose)
                } else {
                    finishAuthorizationLease()
                    authorizationState = DeviceAuthorizationUiState.AuthorityUnknown(purpose)
                    bluetoothRuntime.authorizationEnded()
                    publishBluetooth()
                }
            }
        }
    }

    private fun onAuthorizationExpired(generation: Long, purpose: DeviceAuthorizationPurpose) {
        requireOwnerThread()
        if (closed || generation != activeAuthorizationGeneration) return
        if (deliveringObserver) {
            deferAuthorizationCallback(
                DeferredAuthorizationCallback.Expired(generation, purpose),
                generation,
                purpose,
            )
            return
        }
        finishAuthorizationLease()
        authorizationState = DeviceAuthorizationUiState.Expired(purpose)
        bluetoothRuntime.authorizationEnded()
    }

    private fun armAuthorizationTimeout(generation: Long, purpose: DeviceAuthorizationPurpose) {
        if (authorizationTimeoutLease != null) return
        val timeoutLease = try {
            authorizationScheduler.schedule(DEVICE_AUTHORIZATION_CLAIM_TIMEOUT_MILLIS) {
                onAuthorizationExpired(generation, purpose)
            }
        } catch (_: Exception) {
            finishAuthorizationUnavailable(purpose)
            null
        }
        if (
            timeoutLease != null &&
            !closed &&
            activeAuthorizationGeneration == generation &&
            authorizationState is DeviceAuthorizationUiState.Pending
        ) {
            authorizationTimeoutLease = timeoutLease
        } else {
            try {
                timeoutLease?.close()
            } catch (_: Exception) {
                // The timer no longer has authority even if its adapter reports cleanup failure.
            }
        }
    }

    private fun finishAuthorizationDenied(purpose: DeviceAuthorizationPurpose) {
        finishAuthorizationLease()
        authorizationState = DeviceAuthorizationUiState.Denied(purpose)
        bluetoothRuntime.authorizationEnded()
    }

    private fun finishAuthorizationInvalidResult(purpose: DeviceAuthorizationPurpose) {
        finishAuthorizationLease()
        authorizationState = DeviceAuthorizationUiState.InvalidResult(purpose)
        bluetoothRuntime.authorizationEnded()
    }

    private fun finishAuthorizationUnavailable(purpose: DeviceAuthorizationPurpose) {
        finishAuthorizationLease()
        authorizationState = DeviceAuthorizationUiState.Unavailable(purpose)
        bluetoothRuntime.authorizationEnded()
    }

    private fun finishAuthorizationLease() {
        activeAuthorizationGeneration = 0
        authorizationClaimToken = null
        authorizationCallbackArmed = false
        deferredAuthorizationEvents.clear()
        deferredAuthorizationOverflow = false
        deferredAuthorizationInvalidResult = false
        deferredAuthorizationCallbacks.clear()
        val claim = authorizationLease
        authorizationLease = null
        val timeout = authorizationTimeoutLease
        authorizationTimeoutLease = null
        try {
            claim?.close()
        } catch (_: Exception) {
            // Continue releasing the independently owned timer and runtime authorization state.
        }
        try {
            timeout?.close()
        } catch (_: Exception) {
            // Local authority is already invalidated before cleanup is attempted.
        }
    }

    private fun deferAuthorizationCallback(
        callback: DeferredAuthorizationCallback,
        generation: Long,
        purpose: DeviceAuthorizationPurpose,
    ) {
        if (deferredAuthorizationCallbacks.size >= 8) {
            deferredAuthorizationCallbacks.clear()
            deferredAuthorizationCallbacks.addLast(DeferredAuthorizationCallback.Overflow(generation, purpose))
        } else {
            deferredAuthorizationCallbacks.addLast(callback)
        }
    }

    private fun drainDeferredAuthorizationCallbacks() {
        if (deliveringObserver || closed) return
        while (!deliveringObserver && !closed && deferredAuthorizationCallbacks.isNotEmpty()) {
            when (val callback = deferredAuthorizationCallbacks.removeFirst()) {
                is DeferredAuthorizationCallback.Event -> onAuthorizationEvent(
                    callback.generation,
                    callback.candidate,
                    callback.purpose,
                    callback.event,
                )
                is DeferredAuthorizationCallback.Expired -> onAuthorizationExpired(
                    callback.generation,
                    callback.purpose,
                )
                is DeferredAuthorizationCallback.InvalidResult -> {
                    if (callback.generation == activeAuthorizationGeneration) {
                        finishAuthorizationInvalidResult(callback.purpose)
                    }
                }
                is DeferredAuthorizationCallback.Overflow -> {
                    if (callback.generation == activeAuthorizationGeneration) {
                        finishAuthorizationInvalidResult(callback.purpose)
                    }
                }
            }
        }
    }

    private fun expirePendingAuthorization() {
        val pending = authorizationState
        if (pending is DeviceAuthorizationUiState.Starting || pending is DeviceAuthorizationUiState.Pending) {
            val purpose = when (pending) {
                is DeviceAuthorizationUiState.Starting -> pending.purpose
                is DeviceAuthorizationUiState.Pending -> pending.purpose
                else -> return
            }
            finishAuthorizationLease()
            authorizationState = if (pending is DeviceAuthorizationUiState.Pending) {
                DeviceAuthorizationUiState.AuthorityUnknown(purpose)
            } else {
                DeviceAuthorizationUiState.Unavailable(purpose)
            }
            bluetoothRuntime.authorizationEnded()
        }
    }

    private fun releaseAuthorization(
        next: DeviceAuthorizationUiState,
        endRuntimeAuthorization: Boolean = true,
    ) {
        finishAuthorizationLease()
        authorizationState = next
        if (endRuntimeAuthorization) bluetoothRuntime.authorizationEnded()
    }

    private fun nextAuthorizationGeneration(): Long? {
        if (authorizationGeneration == Long.MAX_VALUE) return null
        authorizationGeneration += 1
        return authorizationGeneration
    }

    private fun validAuthorizationToken(token: String): Boolean =
        token.isNotBlank() && token.length <= MAX_DEVICE_AUTHORIZATION_TOKEN_CHARS

    private fun canContinueAuthorizationStart(
        generation: Long,
        candidate: BleDiscoveredCompanion,
        purpose: DeviceAuthorizationPurpose,
    ): Boolean =
        !closed &&
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            activeAuthorizationGeneration == generation &&
            authorizationState == DeviceAuthorizationUiState.Starting(candidate, purpose) &&
            (bluetoothRuntime.state as? BleRuntimeState.AwaitingAuthorization)?.companion?.endpointToken ==
            candidate.endpointToken

    private fun canRetainAuthorizationCallback(
        generation: Long,
        candidate: BleDiscoveredCompanion,
        purpose: DeviceAuthorizationPurpose,
    ): Boolean =
        !closed &&
            mode == TrailConnectionMode.BLUETOOTH_DEVICE &&
            activeAuthorizationGeneration == generation &&
            authorizationState == DeviceAuthorizationUiState.Starting(candidate, purpose)

    private fun matchesActiveAuthorizationToken(token: String): Boolean =
        validAuthorizationToken(token) && token == authorizationClaimToken
}
