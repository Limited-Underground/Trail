package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionActionRequest

/** Exact-once service owner for one real controller/runtime/facade graph. */
class ConnectedDeviceSessionOwner(
    override val generation: Long,
    private val controller: TrailServiceController,
    observer: ConnectedDeviceSessionLifecycleObserver? = null,
) : ConnectedDeviceSessionPort, AutoCloseable {
    private var nextObserverToken = 0L
    private val observers = linkedMapOf<Long, (TrailAppUiState.BluetoothDevice) -> Unit>()
    private var closed = false
    private var lifecycleObserver = observer
    private var lastState = conservativeState()

    init {
        try {
            require(generation > 0L)
            controller.observe { next ->
                if (closed) return@observe
                val bluetooth = next as? TrailAppUiState.BluetoothDevice ?: return@observe
                lastState = bluetooth.copy(serviceState = ConnectedDeviceServiceUiState.RUNNING)
                runCatching { lifecycleObserver?.onState(lastState) }
                if (!closed) notifyObservers(lastState)
            }
            controller.chooseBluetoothDeviceMode()
            controller.onLifecycleStart()
        } catch (failure: Exception) {
            // Construction did not transfer controller ownership; the service
            // still closes that graph. Release the observation acquired for it.
            closed = true
            releaseLifecycleObserver()
            throw failure
        }
    }

    override val state: TrailAppUiState.BluetoothDevice
        get() = lastState

    override fun observe(observer: (TrailAppUiState.BluetoothDevice) -> Unit): ConnectedDeviceStateObservation? {
        if (closed || observers.size >= MAX_OBSERVERS || nextObserverToken == Long.MAX_VALUE) return null
        nextObserverToken += 1
        val token = nextObserverToken
        observers[token] = observer
        try {
            observer(lastState)
        } catch (_: Exception) {
            removeObserver(token)
            return null
        }
        if (closed || !observers.containsKey(token)) return null
        controller.setStatusRefreshForeground(true)
        return ConnectedDeviceStateObservation { removeObserver(token) }
    }

    override fun refreshPermissionState() {
        if (!closed) controller.refreshPermissionState()
    }

    override fun scan() {
        if (!closed) controller.scanBluetoothDevices()
    }

    override fun refreshBluetoothPreflight() {
        if (!closed) controller.refreshBluetoothPreflight()
    }

    override fun retryDiscovery(): BluetoothRecoveryRefusal? =
        if (closed) BluetoothRecoveryRefusal.OWNER_UNAVAILABLE else controller.retryBluetoothDiscovery()

    override fun authorize(endpointToken: String) {
        if (!closed) controller.selectBluetoothDevice(endpointToken)
    }

    override fun disconnect() {
        if (!closed) controller.disconnectBluetoothDevice()
    }

    override fun connectSavedDevice() {
        if (!closed) controller.connectSavedDevice()
    }

    override fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean =
        !closed && controller.submitText(recipient, text)
    override fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean =
        !closed && controller.submitQuickStatus(recipient, status)
    override fun submitAction(request: CompanionActionRequest): Boolean =
        !closed && controller.submitBluetoothAction(request)
    override fun refreshGroupConfirmation(): Boolean = !closed && controller.refreshGroupConfirmation()
    override fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean =
        !closed && controller.confirmGroupConfirmation(offer)
    override fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean =
        !closed && controller.cancelGroupConfirmation(offer)
    override fun readRadioRegion(): Boolean = !closed && controller.readRadioRegion()
    override fun writeRadioRegion(selectionId: Int): Boolean = !closed && controller.writeRadioRegion(selectionId)
    override fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean =
        !closed && controller.submitBoardGroupAction(action)
    override fun submitGroupNearby(action: V1GroupNearbyAction): Boolean =
        !closed && controller.submitGroupNearby(action)
    override fun submitGroupText(groupId: ULong, text: String): Boolean =
        !closed && controller.submitGroupText(groupId, text)
    override fun deleteGroupChat(groupId: ULong): Boolean = !closed && controller.deleteGroupChat(groupId)
    override fun submitGroupQueue(action: V1GroupQueueAction): Boolean = !closed && controller.submitGroupQueue(action)
    override fun submitDirectAction(action: V1DirectAction): Boolean =
        !closed && controller.submitDirectAction(action)
    override fun submitServerChat(action: V1ServerChatAction): Boolean =
        !closed && controller.submitServerChat(action)
    override fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? =
        if (closed) null else controller.directLocationAuthority(chat)
    override fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? =
        if (closed) null else controller.groupLocationAuthority(group)
    override fun readPublicProfile(): Boolean = !closed && controller.readPublicProfile()
    override fun writePublicProfile(name: String, visible: Boolean): Boolean = !closed && controller.writePublicProfile(name,visible)
    override fun savePersonName(name: String, visible: Boolean?): Boolean = !closed && controller.savePersonName(name,visible)
    override fun readDeviceName(): Boolean = !closed && controller.readDeviceName()
    override fun writeDeviceName(name: String): Boolean = !closed && controller.writeDeviceName(name)
    override fun synchronizeDisplayTime(): Boolean = !closed && controller.synchronizeDisplayTime()

    override fun requestFactoryResetConfirmation(): Boolean =
        !closed && controller.requestFactoryResetConfirmation()

    override fun cancelFactoryResetConfirmation() {
        if (!closed) controller.cancelFactoryResetConfirmation()
    }

    override fun confirmFactoryReset(): Boolean = !closed && controller.confirmFactoryReset()

    override fun retryFactoryResetVerification(): Boolean =
        !closed && controller.retryFactoryResetVerification()

    override fun setDiagnosticsActive(active: Boolean) {
        // Fast reads only while a screen observes; a screen that left cannot keep them on.
        if (!closed && (!active || observers.isNotEmpty())) controller.setDiagnosticsActive(active)
    }

    override fun close() {
        if (closed) return
        closed = true
        observers.clear()
        controller.setStatusRefreshForeground(false)
        try {
            controller.observe(null)
        } finally {
            try {
                controller.close()
            } finally {
                lastState = conservativeState()
                releaseLifecycleObserver()
            }
        }
    }

    private fun releaseLifecycleObserver() {
        val previous = lifecycleObserver
        lifecycleObserver = null
        runCatching { previous?.close() }
    }

    private fun conservativeState() = TrailAppUiState.BluetoothDevice(
        runtimeState = if (closed) BleRuntimeState.Closed else BleRuntimeState.Idle,
        permissionState = NearbyDevicesPermissionState.MISSING,
        permissionRequestInFlight = false,
        permissionWasDenied = false,
        authorizationState = DeviceAuthorizationUiState.None,
        serviceState = if (closed) ConnectedDeviceServiceUiState.START_REQUIRED else ConnectedDeviceServiceUiState.RUNNING,
    )

    private fun removeObserver(token: Long) {
        if (observers.remove(token) != null && observers.isEmpty()) {
            controller.setStatusRefreshForeground(false)
            controller.setDiagnosticsActive(false)
        }
    }

    private fun notifyObservers(next: TrailAppUiState.BluetoothDevice) {
        observers.toList().forEach { (token, observer) ->
            if (closed) return
            try {
                observer(next)
            } catch (_: Exception) {
                removeObserver(token)
            }
        }
    }

    private companion object {
        const val MAX_OBSERVERS = 4
    }
}
