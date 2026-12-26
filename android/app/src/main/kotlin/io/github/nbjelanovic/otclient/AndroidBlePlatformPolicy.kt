package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES
import io.github.nbjelanovic.otprotocol.COMPANION_AUTHORIZATION_PROTOCOL_INFO_MAX_BYTES
import io.github.nbjelanovic.otprotocol.COMPANION_AUTHORIZATION_PROTOCOL_V1_INFO_BYTES
import io.github.nbjelanovic.otprotocol.COMPANION_PROTOCOL_INFO_BYTES
import java.util.UUID

internal const val ANDROID_BLE_MINIMUM_API = 31

data object AndroidBlePlatformPlan {
    const val GATT_SERVICE_UUID = CompanionGattV0Contract.SERVICE_UUID
    const val RETURNING_OWNER_ADVERTISING_UUID = CompanionGattV0Contract.SERVICE_UUID
    const val PAIRABLE_ADVERTISING_UUID = CompanionGattV0Contract.PAIRABLE_ADVERTISING_UUID
    const val AUTO_CONNECT = false
    const val TRANSPORT_LE = 2
    const val WRITE_TYPE_WITH_RESPONSE = 2
    const val SCAN_WINDOW_MILLIS = 30_000L
    /** Saved-board discovery (cold start and periodic reconnect). The single-candidate and
     *  fail-closed ambiguity rules are unchanged; only the time allowed to see a second board
     *  shrinks to the window periodic reconnect already used (I-138, 2026-11-28). */
    const val RETURNING_OWNER_SCAN_WINDOW_MILLIS = 5_000L
    fun enableIndicationValue(): ByteArray = byteArrayOf(0x02, 0x00)
}

/** Add Device admits only the advertising-only D1 marker, never the owned D0 GATT UUID by itself. */
internal object AndroidPairableAdvertisementPolicy {
    private val gattServiceUuid = UUID.fromString(AndroidBlePlatformPlan.GATT_SERVICE_UUID)
    private val pairableAdvertisingUuid = UUID.fromString(AndroidBlePlatformPlan.PAIRABLE_ADVERTISING_UUID)

    fun accepts(advertisedServiceUuids: Collection<UUID>): Boolean =
        advertisedServiceUuids.any { it == pairableAdvertisingUuid } &&
            advertisedServiceUuids.none { it == gattServiceUuid }
}

/**
 * Returning-owner discovery is intentionally disjoint from Add Device. It accepts only the owned
 * D0 advertisement from a device that is already in Android's bonded-device inventory, and rejects
 * any result that also exposes D1 because D1 is reserved for the unowned authorization window.
 */
internal object AndroidReturningOwnerAdvertisementPolicy {
    private val returningOwnerAdvertisingUuid = UUID.fromString(AndroidBlePlatformPlan.RETURNING_OWNER_ADVERTISING_UUID)
    private val pairableAdvertisingUuid = UUID.fromString(AndroidBlePlatformPlan.PAIRABLE_ADVERTISING_UUID)

    fun accepts(advertisedServiceUuids: Collection<UUID>, bonded: Boolean): Boolean =
        bonded &&
            advertisedServiceUuids.any { it == returningOwnerAdvertisingUuid } &&
            advertisedServiceUuids.none { it == pairableAdvertisingUuid }
}

/**
 * Android resolves a bonded peer's private advertising address before reporting its live bond
 * state. Do not compare the scan-time BluetoothDevice object with a bonded-device snapshot: that
 * equality remains address-shaped and can reject a valid resolved private address.
 */
internal object AndroidReturningOwnerBondAdmissionPolicy {
    fun accepts(
        hadBondedInventoryAtStart: Boolean,
        hasCurrentBondedInventory: Boolean,
        scanResultBondState: AndroidSystemBondState?,
    ): Boolean =
        hadBondedInventoryAtStart &&
            hasCurrentBondedInventory &&
            scanResultBondState == AndroidSystemBondState.BONDED
}

object OpaqueEndpointTokenPolicy {
    private const val MAX_GENERATION_ATTEMPTS = 4

    fun accepts(token: String, existing: Collection<String>): Boolean =
        token.isNotBlank() && token.length <= MAX_ENDPOINT_TOKEN_CHARS && token !in existing

    fun generate(existing: Collection<String>, factory: () -> String): String? {
        repeat(MAX_GENERATION_ATTEMPTS) {
            val candidate = factory()
            if (accepts(candidate, existing)) return candidate
        }
        return null
    }
}

internal enum class AndroidBlePlatformOperation {
    START_SCAN,
    STOP_SCAN,
    CONNECT,
    DISCOVER_SERVICES,
    REQUEST_MTU,
    READ_PROTOCOL_INFO,
    READ_FEATURE_DESCRIPTOR,
    ENABLE_STREAM_INDICATIONS,
    WRITE_COMMAND,
    /** I-242: link-layer signal read for the test-build Diagnostics screen; no ATT request. */
    READ_REMOTE_RSSI,
    DISCONNECT,
}

/** Permission ownership remains explicit so cleanup cannot accidentally depend on CONNECT. */
internal object AndroidBleOperationPermissionPolicy {
    fun allows(
        operation: AndroidBlePlatformOperation,
        scanPermissionGranted: Boolean,
        connectPermissionGranted: Boolean,
    ): Boolean = when (operation) {
        AndroidBlePlatformOperation.START_SCAN,
        AndroidBlePlatformOperation.STOP_SCAN,
        -> scanPermissionGranted

        AndroidBlePlatformOperation.CONNECT,
        AndroidBlePlatformOperation.DISCOVER_SERVICES,
        AndroidBlePlatformOperation.REQUEST_MTU,
        AndroidBlePlatformOperation.READ_PROTOCOL_INFO,
        AndroidBlePlatformOperation.READ_FEATURE_DESCRIPTOR,
        AndroidBlePlatformOperation.ENABLE_STREAM_INDICATIONS,
        AndroidBlePlatformOperation.WRITE_COMMAND,
        AndroidBlePlatformOperation.READ_REMOTE_RSSI,
        AndroidBlePlatformOperation.DISCONNECT,
        -> connectPermissionGranted
    }
}

internal enum class AndroidBleCallbackAdmission {
    IGNORE,
    ACCEPT,
    PERMISSION_REVOKED,
}

internal object AndroidBleScanCallbackPolicy {
    fun evaluate(active: Boolean, scanPermissionGranted: Boolean): AndroidBleCallbackAdmission = when {
        !active -> AndroidBleCallbackAdmission.IGNORE
        !scanPermissionGranted -> AndroidBleCallbackAdmission.PERMISSION_REVOKED
        else -> AndroidBleCallbackAdmission.ACCEPT
    }
}

data class AndroidBlePlatformSnapshot(
    val apiLevel: Int,
    val hasBleFeature: Boolean,
    val hasBluetoothAdapter: Boolean,
    val scanPermissionGranted: Boolean,
    val connectPermissionGranted: Boolean,
    val bluetoothEnabled: Boolean,
)

object AndroidBlePreflightPolicy {
    fun evaluate(snapshot: AndroidBlePlatformSnapshot): BlePreflight = when {
        snapshot.apiLevel < ANDROID_BLE_MINIMUM_API -> BlePreflight(BleRuntimeBlock.PLATFORM_UNSUPPORTED)
        !snapshot.hasBleFeature || !snapshot.hasBluetoothAdapter -> BlePreflight(BleRuntimeBlock.BLUETOOTH_UNAVAILABLE)
        !snapshot.scanPermissionGranted -> BlePreflight(BleRuntimeBlock.SCAN_PERMISSION_MISSING)
        !snapshot.connectPermissionGranted -> BlePreflight(BleRuntimeBlock.CONNECT_PERMISSION_MISSING)
        !snapshot.bluetoothEnabled -> BlePreflight(BleRuntimeBlock.BLUETOOTH_DISABLED)
        else -> BlePreflight()
    }
}

data class AndroidGattProfileSnapshot(
    val hasService: Boolean,
    val protocolInfoReadable: Boolean,
    val commandWriteWithResponse: Boolean,
    val commandWriteWithoutResponse: Boolean,
    val streamIndicate: Boolean,
    val streamHasClientConfigurationDescriptor: Boolean,
)

object AndroidGattProfilePolicy {
    fun accepts(profile: AndroidGattProfileSnapshot): Boolean =
        profile.hasService &&
            profile.protocolInfoReadable &&
            profile.commandWriteWithResponse &&
            !profile.commandWriteWithoutResponse &&
            profile.streamIndicate &&
            profile.streamHasClientConfigurationDescriptor
}

internal enum class AndroidGattStage {
    NEW,
    CONNECTING,
    DISCOVERING,
    PROFILE_READY,
    MTU_PENDING,
    MTU_READY,
    PROTOCOL_INFO_PENDING,
    PROTOCOL_INFO_READY,
    INDICATION_SUBSCRIPTION_PENDING,
    READY,
    COMMAND_WRITE_PENDING,
    CLOSED,
}

/** Pure ordering guard around Android's one-outstanding-GATT-operation requirement. */
internal class AndroidGattOperationGate {
    var stage: AndroidGattStage = AndroidGattStage.NEW
        private set
    private var mtuReady = false
    private var protocolInfoReady = false
    private var protocolInfoReturnsToSubscribedSession = false

    fun beginConnection() = move(AndroidGattStage.NEW, AndroidGattStage.CONNECTING)
    fun beginDiscovery() = move(AndroidGattStage.CONNECTING, AndroidGattStage.DISCOVERING)
    fun retryDiscoveryAfterServiceChanged(): Boolean = stage == AndroidGattStage.DISCOVERING
    fun acceptProfile() = move(AndroidGattStage.DISCOVERING, AndroidGattStage.PROFILE_READY)
    fun beginMtuRequest(): Boolean {
        if (stage != AndroidGattStage.PROFILE_READY && stage != AndroidGattStage.PROTOCOL_INFO_READY) return false
        stage = AndroidGattStage.MTU_PENDING
        return true
    }

    fun acceptMtu(): Boolean {
        if (stage != AndroidGattStage.MTU_PENDING) return false
        mtuReady = true
        stage = AndroidGattStage.MTU_READY
        return true
    }

    fun beginProtocolInfoRead(): Boolean {
        if (stage != AndroidGattStage.PROFILE_READY && stage != AndroidGattStage.MTU_READY &&
            stage != AndroidGattStage.READY) return false
        protocolInfoReturnsToSubscribedSession = stage == AndroidGattStage.READY
        stage = AndroidGattStage.PROTOCOL_INFO_PENDING
        return true
    }

    fun acceptProtocolInfo(): Boolean {
        if (stage != AndroidGattStage.PROTOCOL_INFO_PENDING) return false
        protocolInfoReady = true
        stage = if(protocolInfoReturnsToSubscribedSession) AndroidGattStage.READY else AndroidGattStage.PROTOCOL_INFO_READY
        protocolInfoReturnsToSubscribedSession = false
        return true
    }

    fun beginIndicationSubscription(): Boolean {
        if (!mtuReady || !protocolInfoReady) return false
        if (stage != AndroidGattStage.MTU_READY && stage != AndroidGattStage.PROTOCOL_INFO_READY) return false
        stage = AndroidGattStage.INDICATION_SUBSCRIPTION_PENDING
        return true
    }
    fun acceptIndicationSubscription() = move(AndroidGattStage.INDICATION_SUBSCRIPTION_PENDING, AndroidGattStage.READY)
    fun beginCommandWrite() = move(AndroidGattStage.READY, AndroidGattStage.COMMAND_WRITE_PENDING)
    fun acceptCommandWrite() = move(AndroidGattStage.COMMAND_WRITE_PENDING, AndroidGattStage.READY)

    fun acceptsStreamIndication(): Boolean =
        stage == AndroidGattStage.READY || stage == AndroidGattStage.COMMAND_WRITE_PENDING

    // A confirmed Stream subscription can synchronously start a claim. A later
    // Protocol Info read in that subscribed session cannot reopen recovery.
    fun canRestartBeforeClaim(): Boolean = when (stage) {
        AndroidGattStage.PROFILE_READY,
        AndroidGattStage.MTU_PENDING,
        AndroidGattStage.MTU_READY,
        AndroidGattStage.PROTOCOL_INFO_READY,
        AndroidGattStage.INDICATION_SUBSCRIPTION_PENDING -> true
        AndroidGattStage.PROTOCOL_INFO_PENDING -> !protocolInfoReturnsToSubscribedSession
        else -> false
    }

    fun close() {
        stage = AndroidGattStage.CLOSED
    }

    private fun move(expected: AndroidGattStage, next: AndroidGattStage): Boolean {
        if (stage != expected) return false
        stage = next
        return true
    }
}

/** Shared by all GATT leases for the one returning owner, including fresh scan tokens. */
internal class AndroidServiceChangedReconnectBudget {
    private var used = false
    private var refreshedEndpoint: String? = null

    fun allows(returningOwner: Boolean): Boolean = returningOwner && !used

    fun consume() { used = true }

    fun recordRefresh(endpoint: String) { refreshedEndpoint = endpoint }

    fun takeSuccessor(returningOwner: Boolean, endpoint: String): Boolean {
        val matches = returningOwner && refreshedEndpoint == endpoint
        discardSuccessor()
        return matches
    }

    fun discardSuccessor() { refreshedEndpoint = null }

    fun reset() {
        used = false
        discardSuccessor()
    }
}

internal enum class AndroidServiceChangedDiscoveryAction {
    WAIT,
    ACCEPT_PROFILE,
    SCHEDULE_FAILURE_GRACE,
    SCHEDULE_REDISCOVERY,
    CANCEL_FAILURE_AND_SCHEDULE_REDISCOVERY,
    REFRESH_BEFORE_RECONNECT,
    RECONNECT,
    FAIL,
}

private enum class AndroidServiceChangedDiscoveryStage {
    INITIAL_DISCOVERY,
    INITIAL_FAILURE_GRACE,
    SERVICE_CHANGED_WAITING_INITIAL_RESULT,
    REDISCOVERY_PENDING,
    REDISCOVERING,
    ACCEPTED,
    REDISCOVERED,
    CCCD_FAILURE_GRACE,
    LATELY_INVALIDATED,
    REFRESHING_BEFORE_RECONNECT,
    RECONNECT_REQUIRED,
    FAILED,
    CLOSED,
}

/** Allows one recovery when Android reports that its remote GATT cache is stale. */
internal class AndroidServiceChangedDiscoveryGate {
    private var stage = AndroidServiceChangedDiscoveryStage.INITIAL_DISCOVERY

    fun onServiceChanged(): AndroidServiceChangedDiscoveryAction = when (stage) {
        AndroidServiceChangedDiscoveryStage.INITIAL_DISCOVERY -> {
            stage = AndroidServiceChangedDiscoveryStage.SERVICE_CHANGED_WAITING_INITIAL_RESULT
            AndroidServiceChangedDiscoveryAction.WAIT
        }
        AndroidServiceChangedDiscoveryStage.INITIAL_FAILURE_GRACE -> {
            stage = AndroidServiceChangedDiscoveryStage.REDISCOVERY_PENDING
            AndroidServiceChangedDiscoveryAction.CANCEL_FAILURE_AND_SCHEDULE_REDISCOVERY
        }
        AndroidServiceChangedDiscoveryStage.ACCEPTED,
        AndroidServiceChangedDiscoveryStage.CCCD_FAILURE_GRACE -> {
            stage = AndroidServiceChangedDiscoveryStage.LATELY_INVALIDATED
            AndroidServiceChangedDiscoveryAction.REFRESH_BEFORE_RECONNECT
        }
        else -> fail()
    }

    fun onDiscoveryResult(profileAccepted: Boolean): AndroidServiceChangedDiscoveryAction = when (stage) {
        AndroidServiceChangedDiscoveryStage.INITIAL_DISCOVERY -> {
            if (profileAccepted) {
                stage = AndroidServiceChangedDiscoveryStage.ACCEPTED
                AndroidServiceChangedDiscoveryAction.ACCEPT_PROFILE
            } else {
                stage = AndroidServiceChangedDiscoveryStage.INITIAL_FAILURE_GRACE
                AndroidServiceChangedDiscoveryAction.SCHEDULE_FAILURE_GRACE
            }
        }
        AndroidServiceChangedDiscoveryStage.SERVICE_CHANGED_WAITING_INITIAL_RESULT -> {
            stage = AndroidServiceChangedDiscoveryStage.REDISCOVERY_PENDING
            AndroidServiceChangedDiscoveryAction.SCHEDULE_REDISCOVERY
        }
        AndroidServiceChangedDiscoveryStage.REDISCOVERING -> {
            if (profileAccepted) {
                stage = AndroidServiceChangedDiscoveryStage.REDISCOVERED
                AndroidServiceChangedDiscoveryAction.ACCEPT_PROFILE
            } else {
                fail()
            }
        }
        AndroidServiceChangedDiscoveryStage.REFRESHING_BEFORE_RECONNECT -> {
            if (profileAccepted) {
                stage = AndroidServiceChangedDiscoveryStage.RECONNECT_REQUIRED
                AndroidServiceChangedDiscoveryAction.RECONNECT
            } else {
                fail()
            }
        }
        else -> fail()
    }

    fun isReplacingAcceptedProfile(): Boolean =
        stage == AndroidServiceChangedDiscoveryStage.LATELY_INVALIDATED || isRefreshingBeforeReconnect()

    fun isRefreshingBeforeReconnect(): Boolean =
        stage == AndroidServiceChangedDiscoveryStage.REFRESHING_BEFORE_RECONNECT

    fun onStreamCccdWriteNotPermitted(): Boolean {
        if (stage != AndroidServiceChangedDiscoveryStage.ACCEPTED) return false
        stage = AndroidServiceChangedDiscoveryStage.CCCD_FAILURE_GRACE
        return true
    }

    fun onFailureGraceExpired(): AndroidServiceChangedDiscoveryAction =
        if (stage == AndroidServiceChangedDiscoveryStage.INITIAL_FAILURE_GRACE) {
            stage = AndroidServiceChangedDiscoveryStage.REDISCOVERY_PENDING
            AndroidServiceChangedDiscoveryAction.SCHEDULE_REDISCOVERY
        } else {
            fail()
        }

    fun beginRediscovery(): Boolean {
        stage = when (stage) {
            AndroidServiceChangedDiscoveryStage.REDISCOVERY_PENDING -> AndroidServiceChangedDiscoveryStage.REDISCOVERING
            AndroidServiceChangedDiscoveryStage.LATELY_INVALIDATED -> AndroidServiceChangedDiscoveryStage.REFRESHING_BEFORE_RECONNECT
            else -> {
                fail()
                return false
            }
        }
        return true
    }

    fun close() {
        stage = AndroidServiceChangedDiscoveryStage.CLOSED
    }

    private fun fail(): AndroidServiceChangedDiscoveryAction {
        if (stage != AndroidServiceChangedDiscoveryStage.CLOSED) {
            stage = AndroidServiceChangedDiscoveryStage.FAILED
        }
        return AndroidServiceChangedDiscoveryAction.FAIL
    }
}

internal const val ANDROID_GATT_SUCCESS_STATUS = 0
/** ATT error 0x06, Request Not Supported. */
internal const val ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS = 6
internal const val ANDROID_GATT_INSUFFICIENT_AUTHENTICATION_STATUS = 5
internal const val ANDROID_GATT_INSUFFICIENT_AUTHORIZATION_STATUS = 8
internal const val ANDROID_GATT_INSUFFICIENT_ENCRYPTION_STATUS = 15
/** ATT error 0x11, Insufficient Resources: the board is busy and took nothing from the command (I-523). */
internal const val ANDROID_GATT_BUSY_STATUS = 17

/** Allowed details for the stock operation log. No attribute, endpoint or payload data. */
internal enum class AndroidProtocolInfoCallbackFailure(val stackError: Boolean = false) {
    OUT_OF_ORDER,
    WRONG_CHARACTERISTIC,
    INVALID_LENGTH,
    STACK_INTERNAL_ERROR_129(true),
    STACK_ERROR_133(true),
    OTHER_STATUS;

    companion object {
        fun classify(readPending: Boolean, exactCharacteristic: Boolean, status: Int) = when {
            !readPending -> OUT_OF_ORDER
            !exactCharacteristic -> WRONG_CHARACTERISTIC
            status == ANDROID_GATT_SUCCESS_STATUS -> INVALID_LENGTH
            // Native Android GATT_INTERNAL_ERROR and GATT_ERROR, not ATT permission errors.
            status == 0x81 -> STACK_INTERNAL_ERROR_129
            status == 0x85 -> STACK_ERROR_133
            else -> OTHER_STATUS
        }
    }
}

internal enum class AndroidProtectedReadAdmission {
    IGNORE,
    ACCEPT,
    PERMISSION_REVOKED,
    BOND_REQUIRED,
    SECURITY_REQUIRED,
    AUTHORIZATION_REJECTED,
    PLATFORM_FAILURE,
}

/**
 * Pure callback admission for the device-protected ProtocolInfo read. A bonded OS record is only a
 * prerequisite. ACCEPT means the exact characteristic returned one bounded supported-length value;
 * the device-side ATT access checks, not Android bond state, establish protected-path evidence.
 */
internal object AndroidProtectedProtocolInfoReadPolicy {
    fun evaluate(
        active: Boolean,
        connectPermissionGranted: Boolean,
        bondedPrerequisite: Boolean,
        exactCharacteristic: Boolean,
        status: Int,
        valueBytes: Int,
    ): AndroidProtectedReadAdmission = when {
        !active -> AndroidProtectedReadAdmission.IGNORE
        !connectPermissionGranted -> AndroidProtectedReadAdmission.PERMISSION_REVOKED
        !bondedPrerequisite -> AndroidProtectedReadAdmission.BOND_REQUIRED
        !exactCharacteristic -> AndroidProtectedReadAdmission.PLATFORM_FAILURE
        status == ANDROID_GATT_INSUFFICIENT_AUTHENTICATION_STATUS ||
            status == ANDROID_GATT_INSUFFICIENT_ENCRYPTION_STATUS -> AndroidProtectedReadAdmission.SECURITY_REQUIRED
        status == ANDROID_GATT_INSUFFICIENT_AUTHORIZATION_STATUS ->
            AndroidProtectedReadAdmission.AUTHORIZATION_REJECTED
        status != ANDROID_GATT_SUCCESS_STATUS -> AndroidProtectedReadAdmission.PLATFORM_FAILURE
        // D-352: Protocol Info 1.0 is at least 32 bytes; the 0.1 record is exactly 20.
        valueBytes != COMPANION_PROTOCOL_INFO_BYTES &&
            valueBytes != COMPANION_AUTHORIZATION_PROTOCOL_INFO_BYTES &&
            valueBytes !in COMPANION_AUTHORIZATION_PROTOCOL_V1_INFO_BYTES..COMPANION_AUTHORIZATION_PROTOCOL_INFO_MAX_BYTES ->
            AndroidProtectedReadAdmission.PLATFORM_FAILURE
        else -> AndroidProtectedReadAdmission.ACCEPT
    }
}

/**
 * #581 bench (2026-12-21, firmware 6e44e85f): a device from before the version check refuses its unknown kind 0x0d
 * ("selected command refused kind=0x0d reason=3") with an ATT error on the write. Only that write is refused; any
 * error status on the version check's own write, except "busy" (I-523), means "an older device", never a failed link.
 */
internal object AndroidVersionCheckRefusalPolicy {
    fun refused(status: Int, inFlightVersionCheck: Boolean, ownsCharacteristic: Boolean, deadlinePassed: Boolean): Boolean =
        status != ANDROID_GATT_SUCCESS_STATUS && status != ANDROID_GATT_BUSY_STATUS && inFlightVersionCheck &&
            ownsCharacteristic && !deadlinePassed
}

/**
 * OT-0632 (firmware #644): a board refuses a well-formed command of this session whose kind or operation it does not
 * have with ATT error 0x06 (Request Not Supported). Only that write is refused: the board lacks the feature, the link
 * goes on. Every other refusal (0x08 from older boards included) keeps its meaning.
 */
internal object AndroidUnsupportedCommandPolicy {
    fun refused(status: Int, inFlightVersionCheck: Boolean, ownsCharacteristic: Boolean, deadlinePassed: Boolean): Boolean =
        status == ANDROID_GATT_REQUEST_NOT_SUPPORTED_STATUS && !inFlightVersionCheck && ownsCharacteristic && !deadlinePassed
}

/**
 * I-523: a board still working on the request before (or sending a text of its own) refuses a command with ATT 0x11.
 * It took nothing, so the same bytes go again on the same link, [RETRY_MILLIS] later, until [GIVE_UP_MILLIS] after the
 * first refusal; then the command counts as unanswered. 0x08 is never read as "busy", also not from an older board
 * that uses it for both: a lost authorization must end the link.
 */
internal class AndroidBusyCommandRetry {
    private var firstRefusalAt: Long? = null

    /** The wait before the same command goes again, or null once it has been refused for too long. */
    fun refused(now: Long, giveUpMillis: Long = GIVE_UP_MILLIS): Long? {
        val first = firstRefusalAt ?: now.also { firstRefusalAt = it }
        if (now >= first && now - first < giveUpMillis) return RETRY_MILLIS
        firstRefusalAt = null
        return null
    }

    /** The command was taken, or ended another way. */
    fun clear() { firstRefusalAt = null }

    companion object {
        const val RETRY_MILLIS = 400L
        /** Longer than the 5 s a board may hold one request, plus the time it needs to let go of it. */
        const val GIVE_UP_MILLIS = 6_000L
        /**
         * The board takes the second page of its readings only within 5 s of the first and refuses it with 0x08 after
         * that, which ends the link. It is first sent within 3 s ([PARAMETER_SECOND_PAGE_MILLIS]), so it stops in time.
         */
        const val SECOND_PAGE_GIVE_UP_MILLIS = 1_000L

        fun busy(status: Int, ownsCharacteristic: Boolean, deadlinePassed: Boolean): Boolean =
            status == ANDROID_GATT_BUSY_STATUS && ownsCharacteristic && !deadlinePassed
    }
}

internal object AndroidGattCharacteristicOwnershipPolicy {
    fun owns(expected: Any?, callbackValue: Any?): Boolean = expected != null && expected === callbackValue
}

internal object AndroidGattStatusPolicy {
    fun failure(status: Int): BleGattFailure? = when (status) {
        ANDROID_GATT_SUCCESS_STATUS -> null
        ANDROID_GATT_INSUFFICIENT_AUTHENTICATION_STATUS,
        ANDROID_GATT_INSUFFICIENT_ENCRYPTION_STATUS,
        -> BleGattFailure.SECURITY_REJECTED
        ANDROID_GATT_INSUFFICIENT_AUTHORIZATION_STATUS -> BleGattFailure.AUTHORIZATION_REJECTED
        else -> BleGattFailure.PLATFORM_FAILURE
    }
}
