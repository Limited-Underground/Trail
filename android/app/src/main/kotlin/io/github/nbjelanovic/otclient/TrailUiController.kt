package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionActionRequest

/** Observation only. A trigger never replaces Bluetooth preflight. */
enum class BluetoothRecoveryTrigger { BLUETOOTH_TURNED_ON, FOREGROUND_RECHECK }

/** Only public recovery outcomes cross the Activity/service seam. */
enum class BluetoothRecoveryRefusal {
    BLUETOOTH_OFF,
    PERMISSION_REQUIRED,
    PERMISSION_PENDING,
    OWNER_UNAVAILABLE,
    AUTHORIZATION_PENDING,
    RESET_PENDING,
    PLATFORM_BLOCKED,
    STATE_CHANGED,
}

/** Bounded UI command surface shared by the Activity host and the service-owned controller. */
interface TrailUiController {
    val state: TrailAppUiState

    fun observe(observer: ((TrailAppUiState) -> Unit)?)
    fun chooseLocalTestMode()
    fun chooseBluetoothDeviceMode()
    fun returnToModeChoice()
    fun chooseLocalDevice()
    fun cancelLocalSelection()
    fun connectLocalDevice(endpointToken: String)
    fun disconnectLocalDevice()
    fun retryLocalSelection()
    fun submitLocalAction(request: CompanionActionRequest)
    fun beginNearbyDevicesPermissionRequest(): Boolean
    fun onNearbyDevicesPermissionResult()
    fun refreshPermissionState()
    fun startBluetoothService()
    fun scanBluetoothDevices()
    fun retryBluetoothDiscovery(): BluetoothRecoveryRefusal? = BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
    /** I-207: Android reports Bluetooth on again. Look for the saved device without a tap. */
    fun onBluetoothTurnedOn() = Unit
    /** I-208: turn background connection on or off while connected. False when it could not change. */
    fun setBackgroundConnection(on: Boolean): Boolean = false
    fun selectBluetoothDevice(endpointToken: String)
    fun disconnectBluetoothDevice()
    /** I-589: the person disconnected their device and has not asked to connect since; not a lost link. */
    val disconnectedByPerson: Boolean get() = false
    /** I-593: the person stopped the search for their own device and has not asked to connect since. */
    val searchStoppedByPerson: Boolean get() = false
    /** I-589: Connect after that: straight to the saved device, also when the app was restarted. */
    fun connectSavedDevice() = Unit
    /** I-593: from the same cards, the scan for a new device. The saved device stays saved. */
    fun addNewDevice() = Unit
    fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean = false
    fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean = false
    fun submitBluetoothAction(request: CompanionActionRequest): Boolean
    fun refreshGroupConfirmation(): Boolean = false
    fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean = false
    fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean = false
    fun readRadioRegion(): Boolean = false
    fun writeRadioRegion(selectionId: Int): Boolean = false
    fun readPublicProfile(): Boolean = false
    fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean = false
    /** D-398: groups nearby and requests to join. */
    fun submitGroupNearby(action: V1GroupNearbyAction): Boolean = false
    fun submitGroupText(groupId: ULong, text: String): Boolean = false
    /** I-583: deletes an old group's chat from this phone. */
    fun deleteGroupChat(groupId: ULong): Boolean = false
    /** D-481: edits, deletes or sends a group text still on this phone; false when its turn came meanwhile. */
    fun submitGroupQueue(action: V1GroupQueueAction): Boolean = false
    fun submitDirectAction(action: V1DirectAction): Boolean = false
    fun submitServerChat(action: V1ServerChatAction): Boolean = false
    fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? = null
    fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? = null
    fun writePublicProfile(name: String, visible: Boolean): Boolean = false
    /** D-423: the person's one name, saved as the public name and the device's own; [visible] null keeps Discoverable. */
    fun savePersonName(name: String, visible: Boolean?): Boolean = false
    fun readDeviceName(): Boolean = false
    fun writeDeviceName(name: String): Boolean = false
    fun synchronizeDisplayTime(): Boolean = false
    fun requestFactoryResetConfirmation(): Boolean = false
    fun cancelFactoryResetConfirmation() = Unit
    fun confirmFactoryReset(): Boolean = false
    fun retryFactoryResetVerification(): Boolean = false
    /** I-242: the test-build Diagnostics screen is open; read the board and link signal more often. */
    fun setDiagnosticsActive(active: Boolean) = Unit
}

interface TrailLifecycleController : AutoCloseable {
    fun onLifecycleStart()
    fun onLifecycleStop()
}

/** Service-owned subset; implemented by the production Bluetooth controller, never the Activity host. */
interface TrailServiceController : TrailUiController, TrailLifecycleController {
    fun setStatusRefreshForeground(foreground: Boolean) = Unit
    fun refreshBluetoothPreflight() = Unit
}
