package io.github.nbjelanovic.otclient
import io.github.nbjelanovic.otprotocol.CompanionRadioEvent
import io.github.nbjelanovic.otprotocol.CompanionAuthorityCodec
import io.github.nbjelanovic.otprotocol.CompanionTextCarrierCodec
import io.github.nbjelanovic.otprotocol.CompanionTextRecord
import io.github.nbjelanovic.otprotocol.CompanionTextReference
import io.github.nbjelanovic.otprotocol.CompanionTextSend
import io.github.nbjelanovic.otprotocol.CompanionTextResult
import io.github.nbjelanovic.otprotocol.CompanionTextReceived
import io.github.nbjelanovic.otprotocol.CompanionTextDelivery
import io.github.nbjelanovic.otprotocol.CompanionRadioEventCodec
import io.github.nbjelanovic.otprotocol.CompanionRadioEventReceiver
import io.github.nbjelanovic.otprotocol.CompanionLocationCodec
import io.github.nbjelanovic.otprotocol.CompanionLocationOperation
import io.github.nbjelanovic.otprotocol.CompanionLocationReply
import io.github.nbjelanovic.otprotocol.CompanionLocationStatus
import io.github.nbjelanovic.otprotocol.CompanionConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionConfigurationInfo
import io.github.nbjelanovic.otprotocol.CompanionConfigurationFrame
import io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec
import io.github.nbjelanovic.otprotocol.CompanionConfirmationCodec
import io.github.nbjelanovic.otprotocol.COMPANION_MINIMUM_ATT_MTU
import io.github.nbjelanovic.otprotocol.COMPANION_FACTORY_RESET_CAPABILITY
import io.github.nbjelanovic.otprotocol.COMPANION_KNOWN_CAPABILITY_MASK
import io.github.nbjelanovic.otprotocol.COMPANION_STATUS_SNAPSHOT_BYTES
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimOutcome
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationClaimStart
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationProtocolInfoCodec
import io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationProvisionalEvidence
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationPurpose
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationResponsePhase
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationResponseTracker
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationWireCodec
import io.github.nbjelanovic.otprotocol.CompanionAuthorizationWireError
import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import io.github.nbjelanovic.otprotocol.CompanionActionResult
import io.github.nbjelanovic.otprotocol.CompanionActionDisposition
import io.github.nbjelanovic.otprotocol.CompanionActionKind
import io.github.nbjelanovic.otprotocol.CompanionFragment
import io.github.nbjelanovic.otprotocol.CompanionFrameKind
import io.github.nbjelanovic.otprotocol.CompanionProtocolCodec
import io.github.nbjelanovic.otprotocol.CompanionProtocolInfo
import io.github.nbjelanovic.otprotocol.CompanionSemanticCodec
import io.github.nbjelanovic.otprotocol.CompanionSemanticCodecError
import io.github.nbjelanovic.otprotocol.CompanionStatusSnapshot
import io.github.nbjelanovic.otprotocol.CompanionPairingResult
import io.github.nbjelanovic.otprotocol.CompanionPairingState
import io.github.nbjelanovic.otprotocol.CompanionDeviceParameterPages
import io.github.nbjelanovic.otprotocol.CompanionDeviceParameters
import io.github.nbjelanovic.otprotocol.CompanionDeviceParametersCodec

private val configurationScopeCounter = java.util.concurrent.atomic.AtomicLong(0)
private fun nextConfigurationScope(): Long? {
    val value=configurationScopeCounter.updateAndGet { if(it==Long.MAX_VALUE) it else it+1 }
    return value.takeIf { it<Long.MAX_VALUE }
}

internal const val REQUIRED_ACTION_CAPABILITIES = 0x07 or COMPANION_FACTORY_RESET_CAPABILITY
internal const val MAX_DISCOVERED_COMPANIONS = 16
internal const val MAX_PUBLIC_LABEL_CHARS = 64
internal const val MAX_ENDPOINT_TOKEN_CHARS = 256
internal const val DEFAULT_MAX_RECONNECT_ATTEMPTS = 3
internal const val PERIODIC_RECONNECT_DELAY_MILLIS = 15_000L
/** Saved-board retry after a recoverable failure while the app is visible: 5 s, 10 s, 20 s, then every 30 s. */
internal val SAVED_BOARD_RETRY_DELAYS_MILLIS = longArrayOf(5_000L, 10_000L, 20_000L, 30_000L)
internal const val INITIAL_GATT_PROFILE_TIMEOUT_MILLIS = 45_000L
internal const val NEGOTIATION_STEP_TIMEOUT_MILLIS = 15_000L
internal const val ACTION_RESULT_TIMEOUT_MILLIS = 10_000L
/** The board works on one request for at most 5 s; the next one waits for its answer, or this long. */
internal const val BOARD_REQUEST_TIMEOUT_MILLIS = 6_000L

/** I-599: nothing at all heard for this long, over at least [LINK_SILENT_QUESTIONS] questions: the link is lost. */
internal const val LINK_SILENT_MILLIS = 20_000L
internal const val LINK_SILENT_QUESTIONS = 3
/** I-558: how long a saved setting may wait for the lane before the screen says it was not saved. */
internal const val SETTINGS_WRITE_WAIT_MILLIS = 20_000L
/** I-523: the second page of the device's readings is asked only with this much of their 5 s left. */
internal const val PARAMETER_SECOND_PAGE_MILLIS = 2_000L
/**
 * D-309 (I-270): after the board drops a slow request it refuses the rest of that connection. The app
 * reconnects quietly once on a new connection; a second refusal within this time shows the error.
 */
internal const val AUTHORIZATION_RECONNECT_WINDOW_MILLIS = 120_000L
/**
 * I-455 (2026-12-22 bench): a saved board that refused this connection's requests is tried again by itself this
 * often, slower than a board not found, so a board that keeps refusing is not asked in a loop.
 */
internal const val REFUSED_SAVED_BOARD_RETRY_MILLIS = 60_000L
internal const val GROUP_CHAT_POLL_MILLIS = 5_000L
/** Location reads and the phone's fix are looked at this often while the device is connected (D-287). */
internal const val LOCATION_TICK_MILLIS = 5_000L
/** I-212: members' positions are read every second group chat poll (10 s; they change once a minute). */
internal const val GROUP_LOCATION_POLL_TICKS = 2
/** I-550: how many group ticks a join may hold back the members' positions and the group check (a minute). */
internal const val GROUP_JOIN_QUIET_TICKS = 12
/** I-551: the live groups are checked for a change every other group tick. */
internal const val GROUP_CHECK_TICKS = 2
private const val F7_TEXT_DELIVERY_TIMEOUT_MILLIS = 30_000L
private const val CARRIER_DOMAIN_OFFSET = 22
private val QUICK_STATUS_CARRIER_DOMAIN = byteArrayOf('Q'.code.toByte(), 'S'.code.toByte())
private val TEXT_CARRIER_DOMAIN = byteArrayOf('X'.code.toByte(), 'C'.code.toByte())
private val QUICK_STATUS_AUTHORITY_DOMAIN = byteArrayOf('Q'.code.toByte(), 'Y'.code.toByte())
private val TEXT_AUTHORITY_DOMAIN = byteArrayOf('Y'.code.toByte(), '0'.code.toByte())
internal const val STATUS_REFRESH_INTERVAL_MILLIS = 30_000L
/** D-346: a remembered Share on the device refused ("not now") goes again this much later. */
internal const val REMEMBERED_SHARE_RETRY_MS = 5_000L
internal const val PAIRING_STATUS_REFRESH_INTERVAL_MILLIS = 5_000L
/** I-242: board readings while the Diagnostics screen is open (the board collects them every second). */
internal const val DIAGNOSTICS_REFRESH_INTERVAL_MILLIS = 3_000L
/** I-242: the phone's own link signal reading while the Diagnostics screen is open. */
internal const val DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS = 2_000L
/** D-358: the strip's Bluetooth signal is read this often while an app screen is in front (Diagnostics: faster). */
internal const val PHONE_SIGNAL_INTERVAL_MILLIS = 5_000L
internal const val PAIRING_RESULT_FEATURE_UUID = "8d53dc1d-1db7-4cd3-868b-8a527460aa84"
internal const val FACTORY_RESET_RESTART_TIMEOUT_MILLIS = 20_000L
internal const val AUTHORIZATION_RESULT_TIMEOUT_MILLIS = 30_000L
private val RECOVERED_FACTORY_RESET_COMPANION =
    BleDiscoveredCompanion("pending-reset-verification", "Trail device")

object CompanionGattV0Contract {
    const val SERVICE_UUID = "5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d0"
    /** Advertising-only marker for the active unowned pairing window; it is not a GATT service. */
    const val PAIRABLE_ADVERTISING_UUID = "5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d1"
    const val PROTOCOL_INFO_UUID = "5e0f2a01-7c6b-4ea3-a210-0c4f1f43b7d0"
    const val COMMAND_UUID = "5e0f2a02-7c6b-4ea3-a210-0c4f1f43b7d0"
    const val STREAM_UUID = "5e0f2a03-7c6b-4ea3-a210-0c4f1f43b7d0"
    const val PUBLIC_LINK_INFO_UUID = "5e0f2a04-7c6b-4ea3-a210-0c4f1f43b7d0"

    private val publicLinkInfoV0 = byteArrayOf(
        0x4f, 0x54, 0x42, 0x30,
        0x00, 0x00, 0x01, 0x00,
        0x01, 0x00, 0x18, 0x00,
        0x01, 0x01, 0x00, 0x00,
    )

    fun acceptsPublicLinkInfo(value: ByteArray): Boolean = value.contentEquals(publicLinkInfoV0)
}

enum class BleRuntimeBlock {
    ADAPTER_IMPLEMENTATION_MISSING,
    PLATFORM_UNSUPPORTED,
    BLUETOOTH_UNAVAILABLE,
    BLUETOOTH_DISABLED,
    BLUETOOTH_STATE_READ_DENIED,
    SCAN_PERMISSION_MISSING,
    CONNECT_PERMISSION_MISSING,
}

enum class BleRuntimeFailure {
    SCAN_START_FAILED,
    SETUP_LABEL_AMBIGUOUS,
    SETUP_LABEL_CHANGED,
    RETURNING_OWNER_AMBIGUOUS,
    CONNECTION_START_FAILED,
    SECURITY_REQUIREMENT_FAILED,
    MTU_NEGOTIATION_FAILED,
    PROTOCOL_INFO_FAILED,
    STREAM_SUBSCRIPTION_FAILED,
    INITIAL_SNAPSHOT_FAILED,
    NEGOTIATION_TIMEOUT,
    PROTOCOL_VIOLATION,
    RECONNECT_EXHAUSTED,
    SESSION_COUNTER_EXHAUSTED,
    ACTION_WRITE_FAILED,
    ACTION_RESULT_TIMEOUT,
    AUTHORIZATION_CONNECTION_LOST,
    AUTHORIZATION_UNSUPPORTED,
    AUTHORIZATION_UNAVAILABLE,
}

/**
 * Identity-free support detail for the local Android connection boundary.
 *
 * Values must never contain a Bluetooth address, endpoint token, public label, passkey, bond key,
 * exception text, or vendor status payload.
 */
enum class BleConnectionDiagnostic {
    LEASE_UNAVAILABLE,
    START_REJECTED,
    DISCONNECTED_BEFORE_PROFILE,
    GATT_TRANSIENT_LINK,
    GATT_PERMISSION_REVOKED,
    GATT_SECURITY_REJECTED,
    GATT_BOND_REQUIRED,
    GATT_AUTHORIZATION_REJECTED,
    GATT_PLATFORM_FAILURE,
}

data class BlePreflight(
    val blocker: BleRuntimeBlock? = null,
) {
    val isReady: Boolean get() = blocker == null
}

data class BleDiscoveredCompanion(
    val endpointToken: String,
    val publicLabel: String,
)

data class BleSecurityEvidence(
    val encrypted: Boolean,
    val authenticatedBond: Boolean,
    val applicationAuthorized: Boolean,
)

enum class BleGattFailure {
    TRANSIENT_LINK,
    PERMISSION_REVOKED,
    SECURITY_REJECTED,
    BOND_REQUIRED,
    AUTHORIZATION_REJECTED,
    PLATFORM_FAILURE,
}

private fun BleGattFailure.connectionDiagnostic(): BleConnectionDiagnostic = when (this) {
    BleGattFailure.TRANSIENT_LINK -> BleConnectionDiagnostic.GATT_TRANSIENT_LINK
    BleGattFailure.PERMISSION_REVOKED -> BleConnectionDiagnostic.GATT_PERMISSION_REVOKED
    BleGattFailure.SECURITY_REJECTED -> BleConnectionDiagnostic.GATT_SECURITY_REJECTED
    BleGattFailure.BOND_REQUIRED -> BleConnectionDiagnostic.GATT_BOND_REQUIRED
    BleGattFailure.AUTHORIZATION_REJECTED -> BleConnectionDiagnostic.GATT_AUTHORIZATION_REJECTED
    BleGattFailure.PLATFORM_FAILURE -> BleConnectionDiagnostic.GATT_PLATFORM_FAILURE
}

enum class BleSetupLabelIssue { AMBIGUOUS, CHANGED }

sealed interface BleScanEvent {
    data class Candidate(val companion: BleDiscoveredCompanion) : BleScanEvent
    /** Reset-only correlation proof; never a device identity or authorization credential. */
    data class FactoryResetReceiptObserved(val receipt: ULong) : BleScanEvent
    data object Complete : BleScanEvent
    data class Failed(val failure: BleGattFailure, val setupLabelIssue: BleSetupLabelIssue? = null) : BleScanEvent
}

sealed interface BleGattEvent {
    /** Exact lease now owns a non-null GATT transport; this event carries no security proof. */
    data object GattOpened : BleGattEvent
    /** Exact service and characteristic profile discovered; this event carries no security proof. */
    data object ProfileReady : BleGattEvent
    data class SecurityEstablished(val evidence: BleSecurityEvidence) : BleGattEvent
    data class MtuChanged(val mtu: Int) : BleGattEvent
    data class ProtocolInfoRead(val value: ByteArray) : BleGattEvent
    /** Successful exact device-protected read; Android does not independently measure encryption/MITM. */
    data class ProtectedProtocolInfoRead(val value: ByteArray) : BleGattEvent
    data object StreamIndicationsSubscribed : BleGattEvent
    data class StreamIndication(val value: ByteArray) : BleGattEvent
    /** I-242: the phone's received signal strength for this link, in dBm, as Android reports it. */
    data class RemoteSignalRead(val rssiDbm: Int) : BleGattEvent
    /**
     * #581 bench: the device refused the version check's write (an ATT error). A device from before the version check
     * refuses the unknown kind 0x0d; the link goes on.
     */
    data object VersionCheckRefused : BleGattEvent
    /**
     * OT-0632 (firmware #644): the board refused a command's write with ATT 0x06, Request Not Supported: it lacks that
     * kind or operation. The command gets no answer; the link goes on.
     */
    data object CommandNotSupported : BleGattEvent
    /**
     * I-523: the board is busy and took nothing from the command now out (ATT 0x11). The same command goes again on
     * this link, so the wait for its answer starts over.
     */
    data object CommandDelayed : BleGattEvent
    /** I-523: the board stayed busy and never took the command. It gets no answer; the link goes on. */
    data object CommandNotTaken : BleGattEvent
    data class Failed(val failure: BleGattFailure) : BleGattEvent
    data object Disconnected : BleGattEvent
}

enum class BleConnectionPurpose {
    INITIAL_AUTHORIZATION,
    EXISTING_OWNER,
}

interface BleLease : AutoCloseable {
    override fun close()
}

interface BleScanLease : BleLease {
    fun start(): Boolean
}

interface BleGattLease : BleLease {
    val pairingResultSupported: Boolean get() = false
    val deviceParametersSupported: Boolean get() = false
    fun start(): Boolean
    fun requestMtu(mtu: Int): Boolean
    fun readProtocolInfo(): Boolean
    /** Enables Stream indications; Notify-only subscription is not accepted by this v0 boundary. */
    fun subscribeStreamIndications(): Boolean
    fun writeCommandWithResponse(value: ByteArray): Boolean
    /** A position must enter the current ATT write, never wait in a command queue. */
    val immediateCommandAvailable: Boolean get() = false
    fun writeImmediateCommandWithResponse(value: ByteArray): Boolean = false
    /**
     * I-242: asks Android for this link's signal strength. The answer arrives as
     * [BleGattEvent.RemoteSignalRead]; a refused or failed read is simply not reported.
     */
    fun readRemoteSignal(): Boolean = false
}

/**
 * Injectable seam around Android Bluetooth APIs. Implementations must keep endpoint tokens opaque,
 * invoke callbacks serially on the runtime owner thread, and must not infer link encryption or MITM
 * authentication from Android bond state. A concrete Android implementation enters the restricted
 * v0.1 claim path only through an exact device-protected ProtocolInfo read. Test facades may emit
 * [BleGattEvent.SecurityEstablished] as injected evidence. Add Device scans expose only the exact
 * [CompanionGattV0Contract.PAIRABLE_ADVERTISING_UUID]. The selected scan result's in-memory device
 * binding is retained for reconnects within this facade session; GATT discovery still requires only
 * [CompanionGattV0Contract.SERVICE_UUID] and its three fixed characteristics.
 */
interface AndroidBluetoothFacade {
    fun displayTimeSample(): Pair<UInt,Int> = java.time.LocalTime.now().toSecondOfDay().toUInt() to 2
    fun watchDisplayTimeChanges(callback: () -> Unit): BleReconnectLease? = null
    /**
     * The phone's Bluetooth went on or off (or is going off). On is a hint only: the runtime must read current
     * permission and adapter state. Off ends every connection, and Android may not tell the connection so (I-599).
     */
    fun watchBluetoothPower(changed: (on: Boolean) -> Unit): BleReconnectLease? = null
    fun preflight(): BlePreflight
    fun createScan(observer: (BleScanEvent) -> Unit): BleScanLease?
    /** Optional process-restart route; candidates must already be bonded and advertise owned D0 only. */
    fun createReturningOwnerScan(observer: (BleScanEvent) -> Unit): BleScanLease? = null
    /** Short saved-owner check used after fast reconnect attempts have exhausted. */
    fun createPeriodicReturningOwnerScan(observer: (BleScanEvent) -> Unit): BleScanLease? =
        createReturningOwnerScan(observer)
    /** Durably stages one nonzero random receipt before destructive bytes are handed to Android. */
    fun stageFactoryResetReceipt(): ULong? = null
    /** A verified local reset requires explicit fresh setup until a new protected session succeeds. */
    fun requiresFreshSetupAfterVerifiedReset(): Boolean = false
    fun authenticatedSessionReady() = Unit
    /** Loads an unexpired app-private pending receipt after runtime/service process recovery. */
    fun loadPendingFactoryResetReceipt(): ULong? = null
    /** Clears only the exact pending receipt after verified completion, explicit rejection, or expiry. */
    fun clearPendingFactoryResetReceipt(receipt: ULong): Boolean = false
    /**
     * Scans D1 advertisements for an exact receipt match without persisting or matching a MAC,
     * endpoint token, IRK-derived identity, or Android BluetoothDevice object.
     */
    fun createFactoryResetVerificationScan(
        receipt: ULong,
        observer: (BleScanEvent) -> Unit,
    ): BleScanLease? = null
    /**
     * Clears the exact pending receipt and app-owned volatile binding only after a matching D1
     * receipt observation. This never invokes hidden Android bond-removal APIs.
     */
    fun completeFactoryResetVerification(receipt: ULong): FactoryResetLocalCleanupResult =
        FactoryResetLocalCleanupResult.FAILED
    fun createConnection(
        endpointToken: String,
        purpose: BleConnectionPurpose,
        observer: (BleGattEvent) -> Unit,
    ): BleGattLease?
}

/** Production default: no Android Bluetooth implementation and therefore no scan/connect authority. */
class DisabledAndroidBluetoothFacade : AndroidBluetoothFacade {
    override fun preflight() = BlePreflight(BleRuntimeBlock.ADAPTER_IMPLEMENTATION_MISSING)
    override fun createScan(observer: (BleScanEvent) -> Unit): BleScanLease? = null
    override fun createConnection(
        endpointToken: String,
        purpose: BleConnectionPurpose,
        observer: (BleGattEvent) -> Unit,
    ): BleGattLease? = null
}

interface BleReconnectLease : AutoCloseable {
    override fun close()
}

/** Runs callbacks on the runtime owner thread after [schedule] returns; cancellation suppresses unstarted work. */
fun interface BleRuntimeScheduler {
    fun schedule(delayMillis: Long, callback: () -> Unit): BleReconnectLease
}

fun interface BleRuntimeThreadVerifier {
    fun isOwnerThread(): Boolean
}

/** Binds a runtime to the thread on which it is created (the Android owner must create it on main). */
class CreationThreadBleRuntimeVerifier : BleRuntimeThreadVerifier {
    private val ownerThread = Thread.currentThread()
    override fun isOwnerThread(): Boolean = Thread.currentThread() === ownerThread
}

enum class BleNegotiationPhase {
    LINK_SECURITY,
    ATT_MTU,
    PROTOCOL_INFO,
    STREAM_SUBSCRIPTION,
    AUTHORIZATION_CLAIM,
    INITIAL_SNAPSHOT,
}

/** Host-only trusted input; a received event never supplies any of these authorities. */
data class BlePacketAuthorityQuery(val lease: BleGattLease, val callbackGeneration: Long,
    val nonce: UInt, val peer: String) {
    override fun toString() = "BlePacketAuthorityQuery(fields=redacted)"
}
data class BlePacketAuthority(val lease: BleGattLease, val callbackGeneration: Long,
    val nonce: UInt, val peer: String, val group: ULong, val admittedSession: ULong,
    val deviceGeneration: ULong, val expiresAtMillis: Long, val admitted: Boolean = true,
    val radioArmed: Boolean = true,
    val wireBinding: io.github.nbjelanovic.otprotocol.CompanionAuthorityResponse? = null) {
    override fun toString() = "BlePacketAuthority(fields=redacted)"
}
fun interface BlePacketAuthorityProvider { fun current(query: BlePacketAuthorityQuery): BlePacketAuthority? }

/** Copied bounded host observation, never radio authority or durable delivery history. */
data class BlePacketRadioState(val lastEvent: CompanionRadioEvent? = null,
    val terminalEvents: List<CompanionRadioEvent> = emptyList(), val eventId: UInt = 0u,
    val outcomeUnknown: Boolean = false, val lastActionResult: CompanionActionResult? = null) {
    override fun toString() = "BlePacketRadioState(terminals=${terminalEvents.size}, outcomeUnknown=$outcomeUnknown)"
}

/** Opaque, volatile correlation only; this is never a durable message identifier. */
class BlePacketRequestReference internal constructor(
    private val runtimeScope: Any, private val callbackGeneration: Long,
    private val nonce: UInt, private val exchange: UInt, private val deviceGeneration: ULong,
) {
    override fun toString() = "BlePacketRequestReference(redacted)"
}

enum class BlePacketDeliveryPhase {
    AWAITING_ACCEPTANCE, QUEUE_ACCEPTED, TRANSMISSION_COMPLETED, PROTECTED_PEER_ACK,
    AUTHORITATIVE_REJECTION, FAILED, OUTCOME_UNKNOWN, NOT_SENT,
}

data class BlePacketRequestObservation(
    val reference: BlePacketRequestReference, val status: Int,
    val phase: BlePacketDeliveryPhase, val currentAttachment: Boolean = true,
) {
    override fun toString() = "BlePacketRequestObservation(phase=$phase, currentAttachment=$currentAttachment)"
}

data class BlePacketReceivedObservation(val status: Int, val currentAttachment: Boolean = true) {
    override fun toString() = "BlePacketReceivedObservation(currentAttachment=$currentAttachment)"
}

/** A copied projection of the existing bounded receiver, not another transport owner or history. */
data class BlePacketDeliveryObservation(
    val available: Boolean = false, val currentRequest: BlePacketRequestObservation? = null,
    val receivedStatus: BlePacketReceivedObservation? = null, val observationGap: Boolean = false,
) {
    override fun toString() = "BlePacketDeliveryObservation(available=$available, request=${currentRequest?.phase}, gap=$observationGap)"
}

data class BleDeviceParameterReading(
    val snapshot: CompanionDeviceParameters,
    val requestedAtMillis: Long,
    /** I-242: when the last page arrived, on the same clock; ages on the Diagnostics screen count from here. */
    val receivedAtMillis: Long = requestedAtMillis,
    /**
     * D-339 item 1.5: the radio counters of the reading before this one on the same link, so the strip's LoRa arrows
     * light when they went up. Null for the first reading of a link, or when the one before had none.
     */
    val previousRadio: io.github.nbjelanovic.otprotocol.DeviceParameterRadioCounters? = null,
)

/** I-242: the phone-side Bluetooth signal of the current link, read only while Diagnostics is open. */
data class BlePhoneSignalReading(val rssiDbm: Int, val readAtMillis: Long)

data class BleActiveSession(
    val companion: BleDiscoveredCompanion,
    val sessionNonce: Long,
    val snapshot: CompanionStatusSnapshot,
    val protocolInfo: CompanionProtocolInfo,
    val groupLocation: GroupLocationSnapshot,
    val lastActionResult: CompanionActionResult? = null,
    val configuration: BleConfigurationState = BleConfigurationState(),
    val statusReadAtMillis: Long? = null,
    val boardPairing: BoardPairingState? = null,
    val deviceParameters: BleDeviceParameterReading? = null,
    val phoneSignal: BlePhoneSignalReading? = null,
)

enum class FactoryResetLocalCleanupResult {
    CLEARED,
    SYSTEM_BOND_REMAINS,
    FAILED,
}

enum class FactoryResetNotVerifiedReason {
    REQUEST_WRITE_UNCERTAIN,
    REQUEST_REJECTED,
    RESPONSE_TIMEOUT,
    CONNECTION_LOST_BEFORE_ACCEPTANCE,
    MALFORMED_RESPONSE,
    VERIFICATION_UNAVAILABLE,
    VERIFICATION_TIMEOUT,
    WRONG_DEVICE_OBSERVED,
    LOCAL_RECORD_CLEAR_FAILED,
}

sealed interface BleRuntimeState {
    data object Inactive : BleRuntimeState
    data object Idle : BleRuntimeState
    data class Blocked(val reason: BleRuntimeBlock) : BleRuntimeState
    data class Scanning(val candidates: List<BleDiscoveredCompanion>) : BleRuntimeState
    data class ScanComplete(val candidates: List<BleDiscoveredCompanion>) : BleRuntimeState
    data object FindingReturningOwner : BleRuntimeState
    data class AwaitingAuthorization(val companion: BleDiscoveredCompanion) : BleRuntimeState
    data class Connecting(val companion: BleDiscoveredCompanion) : BleRuntimeState
    data class Negotiating(
        val companion: BleDiscoveredCompanion,
        val phase: BleNegotiationPhase,
    ) : BleRuntimeState
    data class Ready(val session: BleActiveSession) : BleRuntimeState
    data class FactoryResetRequesting(val session: BleActiveSession) : BleRuntimeState
    data class FactoryResetErasing(val companion: BleDiscoveredCompanion) : BleRuntimeState
    data class FactoryResetVerifying(val companion: BleDiscoveredCompanion) : BleRuntimeState
    data class FactoryResetNotVerified(
        val companion: BleDiscoveredCompanion,
        val reason: FactoryResetNotVerifiedReason,
        val canRetryVerification: Boolean,
    ) : BleRuntimeState
    data class FactoryResetComplete(val systemBondRemovalRequired: Boolean) : BleRuntimeState
    data class Reconnecting(
        val companion: BleDiscoveredCompanion,
        val attempt: Int,
        val maximumAttempts: Int,
        val connectionDiagnostic: BleConnectionDiagnostic? = null,
        val periodic: Boolean = false,
    ) : BleRuntimeState
    data class Failed(
        val reason: BleRuntimeFailure,
        val connectionDiagnostic: BleConnectionDiagnostic? = null,
    ) : BleRuntimeState
    data object Closed : BleRuntimeState
}

/**
 * Lifecycle-controlled owner for one BLE scan or one GATT connection. This class owns every lease,
 * rejects stale callbacks by generation, performs the accepted GATT v0 negotiation in order, and
 * bounds reconnect and request counters without wrap. It does not implement Android Bluetooth.
 */
class BleCompanionRuntime(
    private val facade: AndroidBluetoothFacade,
    private val scheduler: BleRuntimeScheduler,
    private val maximumReconnectAttempts: Int = DEFAULT_MAX_RECONNECT_ATTEMPTS,
    private val firstRequestId: Long = 1,
    private val threadVerifier: BleRuntimeThreadVerifier = CreationThreadBleRuntimeVerifier(),
    initialGeneration: Long = 0,
    private val evaluationConfirmationEnabled: Boolean = false,
    private val confirmationClockMillis: () -> Long = { System.nanoTime() / 1_000_000L },
    packetV1Enabled: Boolean = false,
    private val packetAuthority: BlePacketAuthorityProvider = BlePacketAuthorityProvider { null },
    private val bluetoothRecoveryObserver: (BluetoothRecoveryTrigger) -> Unit = {},
    benchTextRecord: ByteArray? = null,
    private val deviceParameterObserver: (CompanionDeviceParameters) -> Unit = {},
    /**
     * Retry the saved (bonded, returning-owner) board by itself after a recoverable failure, with
     * backoff, only while an app screen observes this runtime. Off by default; the connected-device
     * service turns it on. It never starts Add Device, pairing or a PIN prompt.
     */
    private val savedBoardAutoRetry: Boolean = false,
    /**
     * I-209: the connected-device service passes [V1GroupChatStore.process], so the conversation and
     * its message numbers outlive this runtime when its owner closes and a new one starts.
     */
    private val groupChatStore: V1GroupChatStore = V1GroupChatStore(),
    /** Task 6: chats outside a group; the service passes [V1DirectChatStore.process], like the group chat. */
    private val directChatStore: V1DirectChatStore = V1DirectChatStore(),
    /** D-309 (I-249): kept across app and phone restarts; the service passes the app's private store. */
    private val stayDisconnected: StayDisconnectedChoice = NoSavedStayDisconnected,
    /** I-501: whether this phone has its own record of who administers a group; the service passes the app's store. */
    private val groupAdministratorKnown: (ULong) -> Boolean = { true },
    /** I-542: a group's members as the device just listed them; empty once the group is cleared. */
    private val groupMembersRead: (ULong, List<V1BoardGroupMember>) -> Unit = { _, _ -> },
    private val groupMembersKnown: (ULong) -> List<V1BoardGroupMember> = { emptyList() },
    /** I-583: a group's own name, from the roster the device just listed. */
    private val groupNameRead: (ULong, String) -> Unit = { _, _ -> },
    /** D-426: the chats with group servers; null in a build without them. */
    private val serverChatStore: V1ServerChatStore? = null,
    /** D-398: groups nearby; the service passes [V1GroupNearbyStore.process]. */
    private val groupNearbyStore: V1GroupNearbyStore = V1GroupNearbyStore(),
    private val appSide: io.github.nbjelanovic.otprotocol.CompanionCompatibilitySide = V1ServerDirect.appSide,
) : AutoCloseable {
    private var onServerChatReceived: (ULong, V1ServerMessage) -> Unit = { _, _ -> }
    private val benchTextPins = F7BenchPins.decode(benchTextRecord)
    private val benchQuickStatus = benchTextPins?.quickStatus == true
    private val packetV1Enabled = packetV1Enabled || benchTextPins != null
    private var benchAuthority: BlePacketAuthorityAdapter? = null
    private var pendingBenchAuthority: BlePacketAuthorityQuery? = null

    init {
        require(maximumReconnectAttempts in 0..16)
        require(firstRequestId in 1..0xffff_ffffL)
        require(initialGeneration in 0..Long.MAX_VALUE)
    }

    @Volatile
    var state: BleRuntimeState = BleRuntimeState.Inactive
        private set

    private var observer: ((BleRuntimeState) -> Unit)? = null
    private var deliveringObserver = false
    private val deferredControlActions = ArrayDeque<DeferredRuntimeControl>()
    private var lifecycleActive = false
    private var bluetoothPowerWatcher: BleReconnectLease? = null
    private var bluetoothPowerToken: Any? = null
    private var closed = false
    private var generation = initialGeneration
    private var scanLease: BleScanLease? = null
    private var gattLease: BleGattLease? = null
    private var gattOpenedObserved = false
    private var reconnectLease: BleReconnectLease? = null
    private var operationTimeoutLease: BleReconnectLease? = null
    private var selected: BleDiscoveredCompanion? = null
    private var reconnectAttempt = 0
    /** D-309 (I-270): when the last quiet reconnect after an authorization refusal began (clock ms), or null. */
    private var authorizationReconnectAt: Long? = null
    private var periodicReconnect = false
    private var lifecycleAuthorizationFailure: BleRuntimeFailure? = null
    private var negotiatedMtu = 0
    private var protocolInfo: CompanionProtocolInfo? = null
    private var configurationInfo: CompanionConfigurationInfo? = null
    private var configurationSession: BleConfigurationSession? = null
    private var groupConfirmationSession: BleGroupConfirmationSession? = null
    private var groupConfirmationTimeout: BleReconnectLease? = null
    private var matchedSetupLabel: V1SetupLabel? = null
    private var configurationTimeout: BleReconnectLease? = null
    private var configurationTimeoutExchange: UInt? = null
    /** Where the events of the connection now in use go. */
    private var gattEvents: ((BleGattEvent) -> Unit)? = null
    /** I-599: questions sent, or that could not be sent, since the device was last heard. */
    private var silentQuestions = 0
    private var silenceTimer: BleReconnectLease? = null
    private var displayTimeChanges: BleReconnectLease? = null
    private var automaticNameReadPending = false
    private var automaticTimeSyncPending = false
    // Task 5: the group conversation outlives each connection; the board has no push, so the phone asks.
    private var onGroupChatReceived: (V1GroupChatMessage) -> Unit = {}
    // Off until the connected-device service turns it on: the automatic group read and polling use the lane.
    private var groupChatEnabled = false
    private var groupChatTimer: BleReconnectLease? = null
    private var groupChatDue = false
    // I-212: read the members' positions every few group chat polls.
    private var groupLocationDue = false
    private var groupChatTicks = 0
    private var groupCheckDue = false
    private var groupJoinTicks = 0
    private fun joinGoesFirst(session: BleConfigurationSession) =
        session.groupJoinRunning && groupJoinTicks < GROUP_JOIN_QUIET_TICKS
    // Task 6: off until the service turns it on; asks the board about chats outside a group.
    private var directChatEnabled = false
    private var onDirectChatReceived: (V1DirectChatEntry, V1DirectMessage) -> Unit = { _, _ -> }
    private var directChatTimer: BleReconnectLease? = null
    private var directChatDue = false
    private var automaticGroupReadPending = false
    /** D-352: the version check is still to be asked on this link. */
    private var automaticCompatibilityPending = false
    // D-286 to D-291: the device keeps location sharing; the phone reads it and feeds its own fix when needed.
    private val locationStaysOn = V1LocationStaysOn(confirmationClockMillis)
    private val locationCommands = V1LocationTaps(confirmationClockMillis)
    private var locationTimer: BleReconnectLease? = null
    private var phoneFixSource: V1PhoneFixSource? = null
    private var onPhoneGpsWanted: (Boolean) -> Unit = {}
    private var phoneGpsRunning = false
    private var phoneGpsWanted = false
    private var pumpingAutomaticConfiguration = false
    private var normalProfileConfirmedAfterPromotion = false
    private var activeSessionNonce = 0L
    private var lastDeviceEventId = 0L
    private var nextRequestId = firstRequestId
    private var pendingAction: PendingAction? = null
    private val packetReceiver = CompanionRadioEventReceiver()
    private val packetProjectionScope = Any()
    var packetDelivery = BlePacketDeliveryObservation()
        private set
    private var quickStatusRecipient: V1QuickStatusRecipient? = null
    private var packetBinding: BlePacketAuthority? = null
    private val textConversation = V1TextConversation()
    private var textOutbox: V1TextOutbox? = null
    private var outboxBinding: io.github.nbjelanovic.otprotocol.CompanionAuthorityResponse? = null
    private var outboxTimer: BleReconnectLease? = null
    private var outboxAttemptId: Long? = null

    /**
     * Turns the group chat on for the connections that follow: the board's groups are read once after
     * each connection and its group texts are asked for. [onReceived] hears each newly received text once.
     */
    internal fun attachGroupChat(onReceived: (V1GroupChatMessage) -> Unit = {}) {
        requireOwnerThread()
        check(state == BleRuntimeState.Inactive)
        groupChatEnabled = true
        onGroupChatReceived = onReceived
    }

    /**
     * I-331 (as I-330 for chats outside a group): a group text tapped while the board's status was being read (about
     * 3 s every half minute), an action was out or a group confirmation was busy was turned away with no word. It now
     * waits its turn and goes first once the lane is free (the refresh's end and the group poll both send it); quick
     * statuses always wait their turn (D-276). A Send that still can't go says why in its chat, and the check is logged.
     */
    fun submitGroupText(groupId: ULong, text: String): Boolean {
        requireOwnerThread()
        if (!groupChatEnabled) return false
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready }
        val guard = when {
            session == null -> V1GroupSendGuard.NOT_CONNECTED
            deliveringObserver -> V1GroupSendGuard.APP_BUSY
            else -> null
        }
        if (session == null || guard != null) {
            groupChatStore.refuse(guard ?: V1GroupSendGuard.NOT_CONNECTED, groupId)
            return false
        }
        if (session.updateNeeded) {
            groupChatStore.refuse(V1GroupSendGuard.UPDATE_NEEDED, groupId)
            return false
        }
        val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
        if (!laneHeld) return configurationOperation { it.sendGroupText(groupId, text) }
        return session.sendGroupText(groupId, text, laneFree = false).also { scheduleGroupChat() }
    }

    /** D-426: a notification for each new text from a group's server. */
    internal fun attachServerChat(onReceived: (ULong, V1ServerMessage) -> Unit) {
        requireOwnerThread()
        check(state == BleRuntimeState.Inactive)
        onServerChatReceived = onReceived
    }

    /** D-426: false when nothing was done; the draft then stays. */
    fun submitServerChat(action: V1ServerChatAction): Boolean {
        requireOwnerThread()
        val store = serverChatStore ?: return false
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver }
        return when (action) {
            is V1ServerChatAction.Seen -> { store.seen(action.groupId, action.id); true }
            is V1ServerChatAction.Delete -> store.delete(action.groupId)
            is V1ServerChatAction.Opened -> {
                session ?: return false
                session.refreshServerChat(action.groupId)
                pumpAutomaticConfiguration()
                true
            }
            is V1ServerChatAction.Turn -> {
                if (session?.turnServerChat(action.groupId, action.on) == true) pumpAutomaticConfiguration()
                else store.want(action.groupId, action.on)
                true
            }
            is V1ServerChatAction.Send -> {
                if (session == null || session.updateNeeded) return false
                val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
                val accepted = if (!laneHeld) configurationOperation { it.sendServerText(action.groupId, action.text, true) }
                    else session.sendServerText(action.groupId, action.text, false)
                if (accepted) action.replaces?.let { store.remove(action.groupId, it) }
                accepted
            }
        }
    }

    internal fun serverChatState(): V1ServerChatState {
        requireOwnerThread()
        val store = serverChatStore ?: return V1ServerChatState()
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready }
        return V1ServerChatState(store.chats, session?.serverChatsDescribed().orEmpty(), store.notKept)
    }

    /** D-398: groups nearby. False: it could not be taken now, and nothing was kept of it. */
    fun submitGroupNearby(action: V1GroupNearbyAction): Boolean {
        requireOwnerThread()
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver } ?: return false
        val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
        if (!laneHeld) return configurationOperation { it.submitGroupNearby(action) }
        return session.submitGroupNearby(action, laneFree = false).also { scheduleGroupChat() }
    }

    internal fun groupNearbyState(): V1GroupNearbyState {
        requireOwnerThread()
        return configurationSession?.takeIf { state is BleRuntimeState.Ready }?.groupNearbyState() ?: V1GroupNearbyState()
    }

    /** D-481: edits, deletes or sends a group text still on this phone; connected or not. */
    fun submitGroupQueue(action: V1GroupQueueAction): Boolean {
        requireOwnerThread()
        if (!groupChatStore.act(action)) return false
        // What the change lets go goes at once.
        if (configurationSession?.groupSendWaiting == true && state is BleRuntimeState.Ready) pumpAutomaticConfiguration()
        return true
    }

    /** I-583: deletes an old group's chat from this phone, connected or not. False for a group the device still uses. */
    fun deleteGroupChat(groupId: ULong): Boolean {
        requireOwnerThread()
        if (!groupChatStore.delete(groupId)) return false
        groupMembersRead(groupId, emptyList())
        return true
    }

    internal fun groupChatState(): V1GroupChatState {
        requireOwnerThread()
        val session = configurationSession
        return if (state is BleRuntimeState.Ready && session != null) session.groupChatState()
        else V1GroupChatState(groupChatStore.available, groupChatStore.messages,
            notice = groupChatStore.notice, noticeGroup = groupChatStore.noticeGroup,
            notices = groupChatStore.noticesByGroup, notKept = groupChatStore.notKept, left = groupChatStore.left,
            lines = groupChatStore.lines)
    }

    /** Turns chats outside a group on for the connections that follow (task 6). */
    internal fun attachDirectChat(onReceived: (V1DirectChatEntry, V1DirectMessage) -> Unit = { _, _ -> }) {
        requireOwnerThread()
        check(state == BleRuntimeState.Inactive)
        directChatEnabled = true
        onDirectChatReceived = onReceived
    }

    fun submitDirectAction(action: V1DirectAction): Boolean {
        requireOwnerThread()
        if (directChatEnabled && action is V1DirectAction.CancelBoardPair) {
            // I-267: the cancel is kept even while the lane is busy; the chat poll answers the device's request.
            val current = ((state as? BleRuntimeState.Ready)?.session?.boardPairing as? BoardPairingState.Ready)
                ?.takeIf { action.attempt.names(it) } ?: return false
            directChatStore.cancelBoardPair(action.attempt)
            (state as? BleRuntimeState.Ready)?.let { publish(BleRuntimeState.Ready(it.session.copy(boardPairing = current))) }
            scheduleDirectChat()
            return true
        }
        if (directChatEnabled && action is V1DirectAction.WatchApprovals) {
            // I-327: asked while the pairing request itself is still out, so never refused for a busy link. Without a
            // configuration session it is kept for the next one.
            val session = configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver }
            if (session == null || !session.submitDirect(action)) {
                directChatStore.approvalWatch = action.on
                if (!action.on) directChatStore.approval = null
            }
            scheduleDirectChat()
            return true
        }
        if (directChatEnabled && action is V1DirectAction.Send) return submitDirectSend(action)
        // D-428: a queued message is only on this phone: changing it needs no device and waits for none.
        if (directChatEnabled && (action is V1DirectAction.EditQueued || action is V1DirectAction.DeleteQueued)) {
            val session = configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver }
            return (if (session != null) session.submitDirect(action) else directChatStore.changeQueue(action))
                .also { scheduleDirectChat() }
        }
        return directChatEnabled && submitDirectOther(action)
    }

    /**
     * I-332 (found with I-330): End chat, Block, Accept, Decline, Approve, Start a chat, Add a person and the other
     * chat actions were turned away with no word while the board's status was being read (about 3 s every half
     * minute), an action was out or a group confirmation held the shared lane. Like a Send they now wait their turn
     * and go first once the lane is free (one waits at a time; a second one is told the device is still answering).
     * One that cannot go at all says why.
     */
    private fun submitDirectOther(action: V1DirectAction): Boolean {
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready }
        if (session == null || deliveringObserver || session.updateNeeded) {
            if (directActionNeedsDevice(action)) {
                directChatStore.notice = when {
                    session == null -> V1DirectChatRules.ACTION_NOT_CONNECTED
                    session.updateNeeded -> V1DirectChatRules.ACTION_UPDATE_NEEDED
                    else -> V1DirectChatRules.ACTION_APP_BUSY
                }
                directChatStore.noticeChat = (action as? V1DirectAction.End)?.binding ?: (action as? V1DirectAction.Block)?.binding
                directChatStore.noticePeer = null
            }
            return false
        }
        val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
        if (!laneHeld) return configurationOperation { it.submitDirect(action) }
        return session.submitDirect(action, laneFree = false).also { scheduleDirectChat() }
    }

    /** I-332: the person's actions that ask the device for something (the rest only change what this phone shows). */
    private fun directActionNeedsDevice(action: V1DirectAction): Boolean = when (action) {
        V1DirectAction.StartChat, is V1DirectAction.EnterCode, V1DirectAction.Decline,
        is V1DirectAction.End, is V1DirectAction.Block, is V1DirectAction.Unblock,
        is V1DirectAction.BlockContact, is V1DirectAction.Approve, is V1DirectAction.Reject,
        V1DirectAction.SearchPeople, is V1DirectAction.AskPerson, is V1DirectAction.StartAgain,
        is V1DirectAction.RemoveContact, is V1DirectAction.SetContactsOnly -> true
        else -> false
    }

    /**
     * I-330 (2026-12-11 PM bench): two typed texts tapped while the board's status was being read (about 3 s every
     * half minute) were turned away with no word. A text or quick status tapped while the status refresh, an action or
     * a group confirmation holds the shared lane now waits its turn and goes first once the lane is free (the refresh's
     * end and the chat poll both pump it). A Send that still can't go says why in its chat, and the check is logged.
     */
    private fun submitDirectSend(action: V1DirectAction.Send): Boolean {
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready }
        // I-442 (2026-12-21 bench, A10 R7): with this phone's device off, a text in a chat that was Ready is kept on the
        // phone (D-428: in the chat's queue) and goes by itself once the chat is back, instead of Send being turned off.
        if (session == null && !deliveringObserver) {
            var refused: V1DirectSendGuard? = null
            if (directChatStore.model.write(action.binding, action.text) { refused = it }) {
                directChatStore.textSent(action.binding.peer)  // D-381
                return true
            }
            // Not a Ready chat: the usual "not connected" refusal; a text that can't be sent says so.
            refused?.takeIf { it != V1DirectSendGuard.CHAT_NOT_READY && it != V1DirectSendGuard.NOT_CONNECTED }?.let {
                directChatStore.refuse(it, action.binding)
                return false
            }
        }
        val guard = when {
            session == null -> V1DirectSendGuard.NOT_CONNECTED
            deliveringObserver -> V1DirectSendGuard.APP_BUSY
            else -> null
        }
        if (session == null || guard != null) {
            directChatStore.refuse(guard ?: V1DirectSendGuard.NOT_CONNECTED, action.binding)
            return false
        }
        if (session.updateNeeded) {
            directChatStore.refuse(V1DirectSendGuard.UPDATE_NEEDED, action.binding)
            return false
        }
        val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
        if (!laneHeld) return configurationOperation { it.submitDirect(action) }
        return session.submitDirect(action, laneFree = false).also { scheduleDirectChat() }
    }

    internal fun directChatState(): V1DirectChatState {
        requireOwnerThread()
        if (!directChatEnabled) return V1DirectChatState(available = false)
        val session = configurationSession
        return if (state is BleRuntimeState.Ready && session != null) session.directChatState() else directChatStore.state()
    }

    /** Asks the board about chats: often while a chat is being started, every few seconds while chats exist. */
    private fun scheduleDirectChat() {
        if (!directChatEnabled || directChatTimer != null || closed || state !is BleRuntimeState.Ready) return
        val session = configurationSession ?: return
        val delay = session.directPollDelayMillis() ?: return
        val callbackGeneration = generation
        directChatTimer = scheduler.schedule(delay) {
            requireOwnerThread()
            directChatTimer = null
            if (accepts(callbackGeneration) && configurationSession === session && state is BleRuntimeState.Ready) {
                directChatDue = true
                pumpAutomaticConfiguration()
                scheduleDirectChat()
            }
        }
    }

    /** Asks the board for group texts every few seconds while it holds a group. */
    private fun scheduleGroupChat() {
        if (!groupChatEnabled || groupChatTimer != null || closed || state !is BleRuntimeState.Ready) return
        val session = configurationSession ?: return
        if (!session.groupChatPollable && !session.serverChatsPollable && !session.groupNearbyPollable &&
            !automaticGroupReadPending) return
        val callbackGeneration = generation
        groupChatTimer = scheduler.schedule(GROUP_CHAT_POLL_MILLIS) {
            requireOwnerThread()
            groupChatTimer = null
            if (accepts(callbackGeneration) && configurationSession === session && state is BleRuntimeState.Ready) {
                groupChatDue = true
                session.serverChatsTick()
                session.groupNearbyTick()
                groupJoinTicks = if (session.groupJoinRunning) groupJoinTicks + 1 else 0
                if (++groupChatTicks % GROUP_LOCATION_POLL_TICKS == 0) groupLocationDue = true
                if (groupChatTicks % GROUP_CHECK_TICKS == 0) groupCheckDue = true
                pumpAutomaticConfiguration()
                scheduleGroupChat()
            }
        }
    }

    /** [onReceived] hears each newly saved received text or status once (task 3 notifications). */
    internal fun attachTextOutbox(storage: V1TextOutboxStorage, onReceived: (V1ReceivedTextEntry) -> Unit = {}) {
        requireOwnerThread()
        check(state == BleRuntimeState.Inactive && textOutbox == null)
        textOutbox = V1TextOutbox(storage, onReceived, nowMillis = confirmationClockMillis)
    }
    private var textOperation = 0uL
    private var textHandedOff = false
    private var textTimeout: BleReconnectLease? = null
    private var textExpiry: BleReconnectLease? = null
    private var packetEventCursor = 0u
    private var packetReceiptFloor = 0uL
    private var packetReceiptGeneration = 0uL
    private var queryingPacketAuthority = false
    private data class PacketOrigin(val exchange: UInt, val detail: Int,
        var handedOff: Boolean = false, var result: CompanionActionResult? = null,
        var terminal: Boolean = false, var observed: Boolean = false)
    private var packetOrigin: PacketOrigin? = null
    private var packetTimeout: BleReconnectLease? = null
    var packetRadioState = BlePacketRadioState()
        private set
    private var factoryResetVerificationTarget: FactoryResetVerificationTarget? = null
    private var authorizationProtocolInfo: CompanionAuthorizationProtocolInfo? = null
    private var authorizationSecurityEvidence: BleSecurityEvidence? = null
    private var authorizationTransportGeneration = 0L
    private var authorizationOperationCounter = 0L
    private var deliveringAuthorizationObserver = false
    private enum class DiscoveryRoute { ADD_DEVICE, RETURNING_OWNER }
    private var retryDiscoveryRoute = DiscoveryRoute.RETURNING_OWNER
    private var pendingSnapshotExchangeId = 0L
    private var statusRefreshForeground = false
    private var statusRefreshTimer: BleReconnectLease? = null
    // I-242: a test-build Diagnostics screen is open. Faster reads, only while an app screen observes.
    private var diagnosticsActive = false
    private var phoneSignalTimer: BleReconnectLease? = null
    // Saved-board automatic retry (see savedBoardAutoRetry). The flags never grant authority: each
    // retry runs the same bonded D0 scan and protected claim as opening the app.
    private var savedBoardSeen = false
    private var savedBoardRetryStopped = false
    /** D-309 (I-249): Device > Disconnect; nothing connects by itself until the person asks to connect. */
    private var personDisconnected = runCatching { stayDisconnected.load() }.getOrDefault(false)
    private var savedBoardRetryEligible = false
    private var savedBoardRetryStep = 0
    private var savedBoardRetryLease: BleReconnectLease? = null
    private var savedBoardRetryToken: Any? = null

    /** True while the current Idle or Failed state will be retried by itself for the saved board. */
    val savedBoardRetryPending: Boolean
        get() = savedBoardRetryEligible
    private var pendingStatusRefresh: PendingStatusRefresh? = null
    /**
     * I-453 (2026-12-22 15:45 bench): a status read that found the lane held. The chat and location reads take the
     * lane again as soon as it frees, so a read that only retried on its own 1 s timer rarely found it free: board A
     * saw no status read for 6 minutes after the pairing, and neither phone ever showed its result. A waiting read
     * now goes first the moment the lane frees.
     */
    private var statusRefreshWaiting = false
    private var lastParameterRequestAtMillis: Long? = null
    private var pairingResultEnabled = false
    private var pairingOrigin: PairingOrigin? = null
    private var lastPairingResult: CompanionPairingResult? = null
    private data class PairingOrigin(val exchangeId: Long, val sessionNonce: Long)
    private val authorizationTracker = CompanionAuthorizationResponseTracker()
    private var authorizationClaim: RuntimeAuthorizationClaim? = null
    private data class PendingAction(
        val exchangeId: Long,
        val request: CompanionActionRequest,
        val pairingDeadlineMillis: Long? = null,
    )
    private data class PendingStatusRefresh(
        val exchangeId: Long,
        val startedAtMillis: Long,
        val pairing: Boolean = false,
        val parameters: ParameterRead? = null,
    )
    private data class ParameterRead(val firstExchange: UInt = 0u, val firstPage: ByteArray? = null)

    private data class FactoryResetVerificationTarget(
        val receipt: ULong,
        val companion: BleDiscoveredCompanion?,
    )
    private data class RuntimeAuthorizationClaim(
        val operationId: Long,
        val companion: BleDiscoveredCompanion,
        val purpose: DeviceAuthorizationPurpose,
        val publicOperationToken: String,
        val observer: (DeviceAuthorizationClaimEvent) -> Unit,
        val automaticReturningOwner: Boolean = false,
        var started: Boolean = false,
        var terminal: Boolean = false,
        var promoted: Boolean = false,
        var pendingReported: Boolean = false,
    )
    private enum class DeferredRuntimeControl { START, STOP, DISCONNECT, CLOSE }

    /**
     * State callbacks are notification-only. Reentrant lifecycle/disconnect/close controls are
     * bounded and deferred (close wins); request, selection, and protocol mutations are rejected.
     */
    fun observe(observer: ((BleRuntimeState) -> Unit)?) {
        requireOwnerThread()
        if (deliveringObserver) return
        this.observer = observer
        deliverState(observer, state)
    }

    @Synchronized
    fun onLifecycleStart() {
        requireOwnerThread()
        if (deliveringObserver) {
            deferControl(DeferredRuntimeControl.START)
            return
        }
        startNow()
    }

    private fun startNow() {
        if (closed || lifecycleActive) return
        lifecycleActive = true
        val token = Any()
        bluetoothPowerToken = token
        bluetoothPowerWatcher = facade.watchBluetoothPower { on ->
            if (on) onBluetoothEnabled(token) else onBluetoothDisabled(token)
        }
        val resetTarget = factoryResetVerificationTarget ?: facade.loadPendingFactoryResetReceipt()?.let { receipt ->
            if (receipt == 0uL) null else FactoryResetVerificationTarget(receipt, companion = null)
        }
        resetTarget?.let {
            factoryResetVerificationTarget = it
            beginFactoryResetVerification(it)
            return
        }
        if (facade.requiresFreshSetupAfterVerifiedReset()) {
            selected = null
            publish(BleRuntimeState.Idle)
            return
        }
        lifecycleAuthorizationFailure?.let {
            publish(BleRuntimeState.Failed(it))
            return
        }
        val remembered = selected
        // The app's Connect may have ended a kept Disconnect while this owner was stopped.
        if (personDisconnected) personDisconnected = runCatching { stayDisconnected.load() }.getOrDefault(true)
        if (remembered == null && personDisconnected) {
            // D-309 (I-249): the person disconnected; reopening the app doesn't undo that.
            val preflight = facade.preflight()
            publish(if (preflight.isReady) BleRuntimeState.Idle else BleRuntimeState.Blocked(preflight.blocker!!))
            return
        }
        if (remembered == null) {
            if (!beginReturningOwnerDiscovery()) {
                val preflight = facade.preflight()
                publish(if (preflight.isReady) BleRuntimeState.Idle
                    else BleRuntimeState.Blocked(preflight.blocker!!))
            }
        } else if (periodicReconnect) {
            beginPeriodicDiscovery()
        } else {
            beginConnection(remembered, isReconnect = true, purpose = BleConnectionPurpose.EXISTING_OWNER)
        }
    }

    /**
     * Starts the separate process-restart route when the platform supports it. Absence of platform
     * support or failed preflight preserves the prior Idle startup behavior; an admitted lease owns
     * its own state and reports concrete startup/callback failures.
     */
    private fun beginReturningOwnerDiscovery(periodicCycle: Boolean = false): Boolean {
        retryDiscoveryRoute = DiscoveryRoute.RETURNING_OWNER
        if (!facade.preflight().isReady) return false
        var callbackGeneration = 0L
        val candidates = linkedMapOf<String, BleDiscoveredCompanion>()
        val scanObserver: (BleScanEvent) -> Unit = { event ->
            onReturningOwnerScanEvent(callbackGeneration, candidates, event, periodicCycle)
        }
        val lease = if (periodicCycle) facade.createPeriodicReturningOwnerScan(scanObserver)
            else facade.createReturningOwnerScan(scanObserver)
        if (lease == null) return false
        val nextGeneration = nextGeneration()
        if (nextGeneration == null) {
            lease.close()
            return true
        }
        callbackGeneration = nextGeneration
        scanLease = lease
        publish(BleRuntimeState.FindingReturningOwner)
        if (!accepts(callbackGeneration) || scanLease !== lease || state !== BleRuntimeState.FindingReturningOwner) {
            return true
        }
        if (!lease.start()) {
            lease.close()
            if (scanLease === lease) scanLease = null
            if (generation == callbackGeneration) {
                val preflight = facade.preflight()
                val remembered = selected
                if (!preflight.isReady) {
                    selected = null
                    publish(BleRuntimeState.Blocked(preflight.blocker!!))
                } else if (periodicCycle && remembered != null) {
                    handleConnectionFailure(remembered, BleRuntimeFailure.SCAN_START_FAILED, transient = true)
                } else {
                    publish(BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED))
                }
            }
        }
        return true
    }

    @Synchronized
    fun onLifecycleStop() {
        requireOwnerThread()
        if (deliveringObserver) {
            deferControl(DeferredRuntimeControl.STOP)
            return
        }
        stopNow()
    }

    private fun stopNow() {
        if (closed || !lifecycleActive) return
        if (authorizationClaim?.let { it.pendingReported || it.terminal } == true) {
            lifecycleAuthorizationFailure = BleRuntimeFailure.AUTHORIZATION_CONNECTION_LOST
            selected = null
        }
        lifecycleActive = false
        releaseBluetoothPowerWatcher()
        invalidateAndRelease()
        authorizationClaim = null
        publish(BleRuntimeState.Inactive)
    }

    private fun releaseBluetoothPowerWatcher() {
        bluetoothPowerToken = null
        val watcher = bluetoothPowerWatcher
        bluetoothPowerWatcher = null
        watcher?.close()
    }

    /** Foreground and adapter-on hints only recover an already blocked live owner. */
    @Synchronized
    fun refreshBluetoothPreflight() {
        requireOwnerThread()
        if (!deliveringObserver && !closed && lifecycleActive && state is BleRuntimeState.Blocked) {
            observeRecovery(BluetoothRecoveryTrigger.FOREGROUND_RECHECK)
        }
        recoverBlockedDiscovery(explicit = false)
    }

    @Synchronized
    private fun onBluetoothEnabled(token: Any) {
        requireOwnerThread()
        if (bluetoothPowerToken !== token || closed || !lifecycleActive) return
        observeRecovery(BluetoothRecoveryTrigger.BLUETOOTH_TURNED_ON)
        recoverBlockedDiscovery(explicit = false)
        // A saved-board retry waiting on its backoff tries at once when Bluetooth comes back.
        retrySavedBoardSoon()
    }

    /**
     * I-599 (2026-12-29 bench): Android 13 closed the connection without a word, and the app went on showing it for
     * minutes. Bluetooth going off is a lost connection like any other: what waits is kept, and it reconnects.
     */
    private fun onBluetoothDisabled(token: Any) {
        requireOwnerThread()
        if (bluetoothPowerToken !== token || closed || !lifecycleActive || gattLease == null) return
        gattEvents?.invoke(BleGattEvent.Disconnected)
    }

    private fun observeRecovery(trigger: BluetoothRecoveryTrigger) {
        runCatching { bluetoothRecoveryObserver(trigger) }
    }

    /** An explicit retry preserves the last discovery route and all protection gates. */
    @Synchronized
    fun retryDiscovery(): BluetoothRecoveryRefusal? {
        requireOwnerThread()
        if (!deliveringObserver && !closed && lifecycleActive) {
            // Try again is the person's action: start the saved-board backoff afresh.
            savedBoardRetryStopped = false
            savedBoardRetryStep = 0
            personAskedToConnect()
        }
        return recoverBlockedDiscovery(explicit = true)
    }

    private fun recoverBlockedDiscovery(explicit: Boolean): BluetoothRecoveryRefusal? {
        requireOwnerThread()
        if (deliveringObserver || closed || !lifecycleActive) return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
        if (state !is BleRuntimeState.Blocked) return BluetoothRecoveryRefusal.STATE_CHANGED
        if (authorizationClaim != null || lifecycleAuthorizationFailure != null) {
            return BluetoothRecoveryRefusal.AUTHORIZATION_PENDING
        }
        if (factoryResetVerificationTarget != null || facade.loadPendingFactoryResetReceipt() != null) {
            return BluetoothRecoveryRefusal.RESET_PENDING
        }
        val preflight = facade.preflight()
        preflight.blocker?.let { return publishRecoveryBlock(it) }

        if (retryDiscoveryRoute == DiscoveryRoute.ADD_DEVICE && explicit) {
            requestScan()
        } else {
            selected = null
            reconnectAttempt = 0
            invalidateAndRelease()
            val mayFindSavedBoard = retryDiscoveryRoute == DiscoveryRoute.RETURNING_OWNER &&
                !facade.requiresFreshSetupAfterVerifiedReset() && !personDisconnected
            if (!mayFindSavedBoard || !beginReturningOwnerDiscovery()) {
                // Recheck if lease creation raced a platform state or permission change.
                facade.preflight().blocker?.let { return publishRecoveryBlock(it) }
                publish(BleRuntimeState.Idle)
            }
        }
        return (state as? BleRuntimeState.Blocked)?.reason?.let(::recoveryRefusal)
    }

    private fun publishRecoveryBlock(reason: BleRuntimeBlock): BluetoothRecoveryRefusal {
        val blocked = BleRuntimeState.Blocked(reason)
        if (state != blocked) publish(blocked)
        return recoveryRefusal(reason)
    }

    private fun recoveryRefusal(reason: BleRuntimeBlock): BluetoothRecoveryRefusal = when (reason) {
        BleRuntimeBlock.BLUETOOTH_DISABLED -> BluetoothRecoveryRefusal.BLUETOOTH_OFF
        BleRuntimeBlock.SCAN_PERMISSION_MISSING,
        BleRuntimeBlock.CONNECT_PERMISSION_MISSING,
        BleRuntimeBlock.BLUETOOTH_STATE_READ_DENIED -> BluetoothRecoveryRefusal.PERMISSION_REQUIRED
        else -> BluetoothRecoveryRefusal.PLATFORM_BLOCKED
    }

    private fun beginReturningOwnerDiscoveryOrFail() {
        if (beginReturningOwnerDiscovery()) return
        val current = facade.preflight()
        publish(if (current.isReady) BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED)
            else BleRuntimeState.Blocked(current.blocker!!))
    }

    @Synchronized
    fun requestScan() {
        requireOwnerThread()
        if (deliveringObserver) return
        if (!lifecycleActive || closed) return
        val failure = (state as? BleRuntimeState.Failed)?.reason
        // A recoverable saved-board failure keeps the saved-board route: Add Device (D1) would
        // never show a board that is already paired.
        // I-443 (2026-12-21 bench): "Couldn't ask your device to approve this phone" on a saved board is a refused
        // request, not a lost pairing; Scan again found nothing because Add Device skips a paired board.
        val retryReturningOwner = retryDiscoveryRoute == DiscoveryRoute.RETURNING_OWNER &&
            (failure == BleRuntimeFailure.CONNECTION_START_FAILED || failure == BleRuntimeFailure.RECONNECT_EXHAUSTED ||
                failure == BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE || (failure != null && savedBoardRetryEligible))
        if (!retryReturningOwner) retryDiscoveryRoute = DiscoveryRoute.ADD_DEVICE
        // An explicit user action resets the saved-board backoff and any earlier stop.
        savedBoardRetryStopped = false
        savedBoardRetryStep = 0
        personAskedToConnect()
        lifecycleAuthorizationFailure = null
        val resetTarget = factoryResetVerificationTarget ?: facade.loadPendingFactoryResetReceipt()?.let { receipt ->
            if (receipt == 0uL) null else FactoryResetVerificationTarget(receipt, companion = null)
        }
        resetTarget?.let {
            factoryResetVerificationTarget = it
            beginFactoryResetVerification(it)
            return
        }
        selected = null
        reconnectAttempt = 0
        invalidateAndRelease()
        authorizationClaim = null
        val preflight = facade.preflight()
        if (!preflight.isReady) {
            publish(BleRuntimeState.Blocked(preflight.blocker!!))
            return
        }
        // The link-failure retry keeps the bonded discovery route and its current authority checks.
        if (retryReturningOwner) {
            beginReturningOwnerDiscoveryOrFail()
            return
        }
        val callbackGeneration = nextGeneration() ?: return
        val candidates = linkedMapOf<String, BleDiscoveredCompanion>()
        val lease = facade.createScan { event -> onScanEvent(callbackGeneration, candidates, event) }
        if (lease == null) {
            publish(BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED))
            return
        }
        scanLease = lease
        publish(BleRuntimeState.Scanning(emptyList()))
        if (!accepts(callbackGeneration) || scanLease !== lease || state !is BleRuntimeState.Scanning) return
        if (!lease.start()) {
            lease.close()
            if (scanLease === lease) scanLease = null
            if (generation == callbackGeneration) {
                publish(BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED))
            }
        }
    }

    @Synchronized
    fun beginAuthorization(endpointToken: String): BleDiscoveredCompanion? {
        requireOwnerThread()
        if (deliveringObserver || !lifecycleActive || closed) return null
        val candidates = when (val current = state) {
            is BleRuntimeState.Scanning -> current.candidates
            is BleRuntimeState.ScanComplete -> current.candidates
            else -> return null
        }
        val candidate = candidates.singleOrNull { it.endpointToken == endpointToken } ?: return null
        selected = null
        reconnectAttempt = 0
        scanLease?.close()
        scanLease = null
        publish(BleRuntimeState.AwaitingAuthorization(candidate))
        return candidate.copy()
    }

    fun authorizationAccepted(endpointToken: String): Boolean {
        requireOwnerThread()
        if (deliveringObserver || !lifecycleActive || closed) return false
        val activeClaim = authorizationClaim
        if (
            activeClaim != null &&
            activeClaim.companion.endpointToken == endpointToken &&
            activeClaim.terminal &&
            activeClaim.promoted &&
            authorizationTracker.allowsNormalCompanionTraffic(authorizationTransportGeneration.toULong())
        ) return true
        val awaiting = state as? BleRuntimeState.AwaitingAuthorization ?: return false
        if (awaiting.companion.endpointToken != endpointToken) return false
        selected = awaiting.companion
        reconnectAttempt = 0
        beginConnection(
            awaiting.companion,
            isReconnect = false,
            purpose = BleConnectionPurpose.INITIAL_AUTHORIZATION,
        )
        return true
    }

    fun authorizationEnded() {
        requireOwnerThread()
        if (deliveringObserver || closed) return
        if (authorizationClaim != null) {
            selected = null
            invalidateAndRelease()
            authorizationClaim = null
            publish(if (lifecycleActive) BleRuntimeState.Idle else BleRuntimeState.Inactive)
            return
        }
        if (state !is BleRuntimeState.AwaitingAuthorization) return
        selected = null
        reconnectAttempt = 0
        invalidateAndRelease()
        publish(if (lifecycleActive) BleRuntimeState.Idle else BleRuntimeState.Inactive)
    }

    /**
     * Runtime-backed claim seam used by the explicit Bluetooth mode. It remains fail-closed unless
     * the exact device-protected v0.1 ProtocolInfo path is admitted on this runtime owner thread.
     */
    fun createAuthorizationClaim(
        endpointToken: String,
        purpose: DeviceAuthorizationPurpose,
        observer: (DeviceAuthorizationClaimEvent) -> Unit,
    ): DeviceAuthorizationClaimLease? {
        requireOwnerThread()
        if (deliveringObserver || closed || !lifecycleActive || authorizationClaim != null) return null
        val awaiting = state as? BleRuntimeState.AwaitingAuthorization ?: return null
        if (awaiting.companion.endpointToken != endpointToken) return null
        if (authorizationOperationCounter == Long.MAX_VALUE) return null
        authorizationOperationCounter += 1
        val operationId = authorizationOperationCounter
        val claim = RuntimeAuthorizationClaim(
            operationId,
            awaiting.companion,
            purpose,
            "wire-claim-$operationId",
            observer,
        )
        authorizationClaim = claim
        return object : DeviceAuthorizationClaimLease {
            private var closed = false

            override fun start(): Boolean {
                requireOwnerThread()
                if (closed) return false
                return startAuthorizationClaim(operationId)
            }

            override fun close() {
                requireOwnerThread()
                if (closed) return
                closed = true
                closeAuthorizationClaim(operationId)
            }
        }
    }

    private fun startAuthorizationClaim(operationId: Long): Boolean {
        val claim = authorizationClaim
        if (
            claim == null || claim.operationId != operationId || claim.started || claim.terminal ||
            state !is BleRuntimeState.AwaitingAuthorization
        ) return false
        claim.started = true
        personAskedToConnect()
        selected = claim.companion
        reconnectAttempt = 0
        beginConnection(
            claim.companion,
            isReconnect = false,
            purpose = BleConnectionPurpose.INITIAL_AUTHORIZATION,
        )
        // Once connection startup is admitted, injected/platform callbacks may synchronously reach
        // Pending or a terminal local/device result before beginConnection returns. Those callbacks
        // retain authority, so start must report true even if the claim has already ended.
        return true
    }

    private fun closeAuthorizationClaim(operationId: Long) {
        val claim = authorizationClaim ?: return
        if (claim.operationId != operationId || claim.terminal) return
        selected = null
        invalidateAndRelease()
        authorizationClaim = null
        publish(if (lifecycleActive) BleRuntimeState.Idle else BleRuntimeState.Inactive)
    }

    @Synchronized
    fun disconnect() {
        requireOwnerThread()
        if (deliveringObserver) {
            deferControl(DeferredRuntimeControl.DISCONNECT)
            return
        }
        disconnectNow()
    }

    /**
     * D-309 (I-249): the person's Device > Disconnect. Like [disconnect], and remembered: the app stays
     * disconnected, also when reopened or after a phone restart, until the person asks to connect
     * ([requestScan], [retryDiscovery] or choosing a device).
     */
    @Synchronized
    fun disconnectAndStay() {
        requireOwnerThread()
        if (deliveringObserver || closed) return
        personDisconnected = true
        // I-589: only leaving a connected device is a Disconnect; stopping a scan or a search is not.
        if (state is BleRuntimeState.Ready) runCatching { stayDisconnected.saveFromDevice(true) }
        // I-593: a phone that has used a device can go back to it; one that never did still gets the scan.
        else if (savedBoardUsed && !resetUnderWay()) runCatching { stayDisconnected.saveStoppedSearch(true) }
        runCatching { stayDisconnected.save(true) }
        disconnectNow()
    }

    private val savedBoardUsed: Boolean get() = savedBoardSeen || textOutbox?.recipient != null

    private fun resetUnderWay() = factoryResetVerificationTarget != null ||
        facade.loadPendingFactoryResetReceipt() != null || facade.requiresFreshSetupAfterVerifiedReset()

    /** I-589: Connect after a Disconnect. Looks for the saved device at once, as opening the app does. */
    @Synchronized
    fun connectSavedBoard() {
        requireOwnerThread()
        if (deliveringObserver || closed || !lifecycleActive || state !== BleRuntimeState.Idle) return
        if (resetUnderWay()) return requestScan()
        savedBoardRetryStopped = false
        savedBoardRetryStep = 0
        personAskedToConnect()
        lifecycleAuthorizationFailure = null
        selected = null
        reconnectAttempt = 0
        periodicReconnect = false
        invalidateAndRelease()
        authorizationClaim = null
        beginReturningOwnerDiscoveryOrFail()
    }

    private fun personAskedToConnect() {
        if (!personDisconnected) return
        personDisconnected = false
        runCatching { stayDisconnected.save(false) }
    }

    private fun disconnectNow() {
        if (closed) return
        if (
            state is BleRuntimeState.FactoryResetRequesting ||
            state is BleRuntimeState.FactoryResetErasing ||
            state is BleRuntimeState.FactoryResetVerifying
        ) return
        // Stop reconnecting / Cancel is the person's choice: no automatic saved-board retry after it.
        if (lifecycleActive) savedBoardRetryStopped = true
        selected = null
        reconnectAttempt = 0
        invalidateAndRelease()
        authorizationClaim = null
        publish(if (lifecycleActive) BleRuntimeState.Idle else BleRuntimeState.Inactive)
    }

    @Synchronized
    fun submitAction(request: CompanionActionRequest): Boolean {
        requireOwnerThread()
        if (request.kind == CompanionActionKind.FACTORY_RESET ||
            (benchQuickStatus && request.kind == CompanionActionKind.QUICK_STATUS)) return false
        return submitActionInternal(request, factoryResetAuthorized = false)
    }

    /** The service owns the connection. Only a live Activity observation can enable polling. */
    @Synchronized
    fun setStatusRefreshForeground(foreground: Boolean) {
        requireOwnerThread()
        if (closed || foreground == statusRefreshForeground) return
        statusRefreshForeground = foreground
        if (foreground) {
            scheduleStatusRefresh(0)
            // Back on screen: a waiting saved-board retry tries at once with a fresh backoff.
            retrySavedBoardSoon()
            schedulePhoneSignal()
        } else {
            statusRefreshTimer?.close()
            statusRefreshTimer = null
            // No saved-board retry scans while no app screen observes this runtime.
            closeSavedBoardRetryTimer()
            closePhoneSignalTimer()
        }
    }

    /**
     * I-242: the test-build Diagnostics screen is open (true) or closed (false). While open and an
     * app screen observes, board readings are asked for every [DIAGNOSTICS_REFRESH_INTERVAL_MILLIS]
     * instead of every [STATUS_REFRESH_INTERVAL_MILLIS], through the same status lane that already
     * waits for texts and configuration, and the phone's link signal is read every
     * [DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS]. Closing it returns to the normal pace.
     */
    @Synchronized
    fun setDiagnosticsActive(active: Boolean) {
        requireOwnerThread()
        if (closed || active == diagnosticsActive) return
        diagnosticsActive = active
        if (active) {
            // A refresh in flight schedules the next one at the faster pace when it finishes.
            if (pendingStatusRefresh == null && canRefreshStatus()) scheduleStatusRefresh(0)
            // The strip's slower read gives way to Diagnostics' faster one.
            closePhoneSignalTimer()
            schedulePhoneSignal()
        } else {
            // D-358: the strip keeps showing the signal, read at its own slower pace.
            closePhoneSignalTimer()
            schedulePhoneSignal()
        }
    }

    private fun schedulePhoneSignal() {
        // D-358: the strip shows the link's signal while an app screen is in front and the link is ready;
        // Diagnostics reads it faster (and keeps its own timer while the link is being set up).
        if (closed || !statusRefreshForeground || phoneSignalTimer != null) return
        if (!diagnosticsActive && state !is BleRuntimeState.Ready) return
        val callbackGeneration = generation
        phoneSignalTimer = scheduler.schedule(
            if (diagnosticsActive) DIAGNOSTICS_PHONE_SIGNAL_INTERVAL_MILLIS else PHONE_SIGNAL_INTERVAL_MILLIS) {
            requireOwnerThread()
            phoneSignalTimer = null
            if (closed || !statusRefreshForeground) return@schedule
            if (!diagnosticsActive && state !is BleRuntimeState.Ready) return@schedule
            // Only the current Ready link; a refused read is retried at the next tick.
            if (accepts(callbackGeneration) && state is BleRuntimeState.Ready) {
                runCatching { gattLease?.readRemoteSignal() }
            }
            schedulePhoneSignal()
        }
    }

    private fun closePhoneSignalTimer() {
        phoneSignalTimer?.close()
        phoneSignalTimer = null
    }

    private fun acceptPhoneSignal(rssiDbm: Int) {
        val ready = state as? BleRuntimeState.Ready ?: return
        // Android reports -127..20 dBm; anything else is not a reading.
        if (rssiDbm !in -127..20) return
        val now = confirmationClockMillis()
        if (now < 0) return
        // The same value read again changes nothing on screen: not published, outside Diagnostics (its age counts).
        if (!diagnosticsActive && ready.session.phoneSignal?.rssiDbm == rssiDbm) return
        publish(BleRuntimeState.Ready(ready.session.copy(phoneSignal = BlePhoneSignalReading(rssiDbm, now))))
    }

    private fun savedBoardRetryAllowed(next: BleRuntimeState): Boolean {
        if (!savedBoardAutoRetry || closed || !lifecycleActive || savedBoardRetryStopped || personDisconnected ||
            retryDiscoveryRoute != DiscoveryRoute.RETURNING_OWNER || authorizationClaim != null ||
            factoryResetVerificationTarget != null || lifecycleAuthorizationFailure != null
        ) return false
        val recoverable = when (next) {
            // Board not found: retry only for a board this phone has used before (I-141 recipient or
            // a bonded saved board seen by this owner). First use stays an explicit Add Device.
            BleRuntimeState.Idle -> savedBoardUsed
            is BleRuntimeState.Failed -> savedBoardFailureRecoverable(next)
            else -> false
        }
        return recoverable && !facade.requiresFreshSetupAfterVerifiedReset()
    }

    /** Failures that need the person (bond removed, refused, permission, ambiguity, old firmware) stay shown. */
    private fun savedBoardFailureRecoverable(failed: BleRuntimeState.Failed): Boolean {
        when (failed.connectionDiagnostic) {
            BleConnectionDiagnostic.GATT_PERMISSION_REVOKED,
            BleConnectionDiagnostic.GATT_SECURITY_REJECTED,
            BleConnectionDiagnostic.GATT_BOND_REQUIRED -> return false
            // I-455 (2026-12-22 bench): the board refused a request on a connection it had accepted ("Couldn't ask
            // your device to approve this phone"). After board B restarted the S24 stayed on that error for about
            // 5 minutes, and Scan again connected at once. The board refusing this phone itself is a Denied claim,
            // which still stops every retry; a refused request is tried again, every minute.
            BleConnectionDiagnostic.GATT_AUTHORIZATION_REJECTED ->
                return failed.reason == BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE
            else -> Unit
        }
        return when (failed.reason) {
            BleRuntimeFailure.SETUP_LABEL_AMBIGUOUS,
            BleRuntimeFailure.SETUP_LABEL_CHANGED,
            BleRuntimeFailure.RETURNING_OWNER_AMBIGUOUS,
            BleRuntimeFailure.AUTHORIZATION_UNSUPPORTED,
            BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED -> false
            else -> true
        }
    }

    /** Runs on every published state, before observers see it, so presentation reads a current flag. */
    private fun updateSavedBoardRetry(next: BleRuntimeState) {
        if (!savedBoardAutoRetry) return
        val eligible = savedBoardRetryAllowed(next)
        savedBoardRetryEligible = eligible
        closeSavedBoardRetryTimer()
        if (!eligible) return
        val delays = SAVED_BOARD_RETRY_DELAYS_MILLIS
        val delay = delays[savedBoardRetryStep.coerceAtMost(delays.size - 1)]
        savedBoardRetryStep = (savedBoardRetryStep + 1).coerceAtMost(delays.size)
        val refused = (next as? BleRuntimeState.Failed)?.connectionDiagnostic ==
            BleConnectionDiagnostic.GATT_AUTHORIZATION_REJECTED
        armSavedBoardRetry(if (refused) REFUSED_SAVED_BOARD_RETRY_MILLIS else delay)
    }

    /** Foreground return, Bluetooth on: reset the backoff and try at once (through the scheduler). */
    private fun retrySavedBoardSoon() {
        // Only schedules; the timer callback rechecks every condition on its own turn.
        if (!savedBoardAutoRetry || closed || !lifecycleActive) return
        val current = state
        if (savedBoardRetryEligible && (current === BleRuntimeState.Idle || current is BleRuntimeState.Failed)) {
            savedBoardRetryStep = 0
            armSavedBoardRetry(0)
            return
        }
        // The existing periodic saved-board reconnect also tries at once when the app returns.
        val waiting = current as? BleRuntimeState.Reconnecting ?: return
        if (!waiting.periodic || reconnectLease == null || !statusRefreshForeground ||
            selected?.endpointToken != waiting.companion.endpointToken) return
        reconnectLease?.close()
        val scheduleGeneration = generation
        val attempt = reconnectAttempt
        reconnectLease = scheduler.schedule(0) { onReconnectTimer(scheduleGeneration, waiting.companion, attempt) }
    }

    private fun armSavedBoardRetry(delayMillis: Long) {
        closeSavedBoardRetryTimer()
        if (!statusRefreshForeground) return
        val token = Any()
        savedBoardRetryToken = token
        savedBoardRetryLease = scheduler.schedule(delayMillis) { onSavedBoardRetryTimer(token) }
    }

    private fun closeSavedBoardRetryTimer() {
        savedBoardRetryToken = null
        val lease = savedBoardRetryLease
        savedBoardRetryLease = null
        lease?.close()
    }

    @Synchronized
    private fun onSavedBoardRetryTimer(token: Any) {
        requireOwnerThread()
        if (savedBoardRetryToken !== token) return
        savedBoardRetryToken = null
        savedBoardRetryLease = null
        val current = state
        if (deliveringObserver || closed || !lifecycleActive || !statusRefreshForeground || !savedBoardRetryEligible ||
            authorizationClaim != null || (current !== BleRuntimeState.Idle && current !is BleRuntimeState.Failed)
        ) return
        // Same route as opening the app: a bounded bonded D0 scan, then the protected owner claim.
        selected = null
        reconnectAttempt = 0
        periodicReconnect = false
        invalidateAndRelease()
        val preflight = facade.preflight()
        if (!preflight.isReady) {
            // Bluetooth off or permission gone: the Blocked recovery (Bluetooth on, foreground) owns it.
            publish(BleRuntimeState.Blocked(preflight.blocker!!))
            return
        }
        beginReturningOwnerDiscoveryOrFail()
    }

    private fun scheduleStatusRefresh(delayMillis: Long) {
        statusRefreshTimer?.close()
        statusRefreshTimer = null
        if (!canRefreshStatus()) return
        val callbackGeneration = generation
        statusRefreshTimer = scheduler.schedule(delayMillis) {
            requireOwnerThread()
            if (accepts(callbackGeneration) && canRefreshStatus()) {
                statusRefreshTimer = null
                requestStatusRefresh()
            }
        }
    }

    private fun canRefreshStatus() = statusRefreshForeground && state is BleRuntimeState.Ready &&
        normalProfileConfirmedAfterPromotion &&
        (configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE || canPollPacketParameters())

    private fun canPollPacketParameters() = packetV1Enabled &&
        configurationInfo?.minorVersion == CompanionAuthorityCodec.PROFILE &&
        gattLease?.deviceParametersSupported == true

    private fun statusRefreshInterval(): Long {
        val pairing = (state as? BleRuntimeState.Ready)?.session?.boardPairing
        val normal = if ((pairing is BoardPairingState.Ready && confirmationClockMillis() < pairing.deadlineMillis) ||
            (pairing is BoardPairingState.Result && pairing.result.state == CompanionPairingState.PAIRED_LOCAL))
            PAIRING_STATUS_REFRESH_INTERVAL_MILLIS
            else STATUS_REFRESH_INTERVAL_MILLIS
        return if (diagnosticsActive || radioWatched()) minOf(normal, DIAGNOSTICS_REFRESH_INTERVAL_MILLIS) else normal
    }

    private fun parameterRefreshInterval(): Long =
        if (diagnosticsActive || radioWatched()) DIAGNOSTICS_REFRESH_INTERVAL_MILLIS else STATUS_REFRESH_INTERVAL_MILLIS

    /**
     * D-339 item 1.5: the strip's LoRa arrows follow the device's radio counters. While an app screen (and so the
     * strip) is in front and the device reports those counters, its readings come every
     * [DIAGNOSTICS_REFRESH_INTERVAL_MILLIS]. A device that reports none keeps the normal pace: no extra reads. The
     * reads go through the same status lane, which waits while a text, chat or group request is out.
     */
    private fun radioWatched(): Boolean = statusRefreshForeground &&
        (state as? BleRuntimeState.Ready)?.session?.deviceParameters?.snapshot?.radioCounters != null

    private fun requestStatusRefresh() {
        val packetParameters = canPollPacketParameters()
        if (deliveringObserver || textLaneBusy() || (packetParameters && packetOrigin?.terminal == false)) {
            statusRefreshWaiting = true
            scheduleStatusRefresh(1_000)
            return
        }
        statusRefreshWaiting = false
        statusRefreshTimer?.close()
        statusRefreshTimer = null
        val exchange = nextRequestId
        val started = confirmationClockMillis()
        if (exchange !in 1..0xffff_ffffL || started < 0) return
        if (packetParameters) {
            requestParameterPage(ParameterRead(), started, started)
            return
        }
        val encoded = encodeNormalFragment(CompanionFragment(
            kind = CompanionFrameKind.SNAPSHOT_REQUEST,
            sessionNonce = activeSessionNonce,
            exchangeId = exchange,
            payload = if (pairingResultEnabled) CompanionSemanticCodec.encodePairingSnapshotRequest()
                else CompanionSemanticCodec.encodeSnapshotRequest(),
        )) ?: return
        writeStatusRefresh(PendingStatusRefresh(exchange, started, pairingResultEnabled), encoded,
            ACTION_RESULT_TIMEOUT_MILLIS)
    }

    private fun writeStatusRefresh(pending: PendingStatusRefresh, encoded: ByteArray, answerMillis: Long) {
        val lease = gattLease ?: return finishStatusRefresh()
        val callbackGeneration = generation
        nextRequestId++
        pendingStatusRefresh = pending
        questionOut()
        val written = runCatching { lease.writeCommandWithResponse(encoded) }.getOrDefault(false)
        if (!accepts(callbackGeneration) || pendingStatusRefresh !== pending) return
        if (!written) return finishStatusRefresh()
        armStatusRefreshTimeout(pending, answerMillis)
    }

    /** Retain the shared command slot until the reply, or until the board can no longer be working on the request. */
    private fun armStatusRefreshTimeout(pending: PendingStatusRefresh, answerMillis: Long) {
        val callbackGeneration = generation
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        val timeout = scheduler.schedule(answerMillis) {
            requireOwnerThread()
            if (accepts(callbackGeneration) && pendingStatusRefresh === pending) {
                // A cached feature descriptor can outlive a firmware change. A missing optional
                // response retires only the extension for this link, then uses ordinary status.
                if (pending.pairing) {
                    pairingResultEnabled = false
                    val ready = state as? BleRuntimeState.Ready
                    if (ready?.session?.boardPairing is BoardPairingState.Result) {
                        publish(BleRuntimeState.Ready(ready.session.copy(boardPairing = BoardPairingState.Unknown)))
                    }
                }
                finishStatusRefresh()
            }
        }
        if (accepts(callbackGeneration) && pendingStatusRefresh === pending) operationTimeoutLease = timeout
        else timeout.close()
    }

    private fun requestParameterPage(read: ParameterRead, startedAt: Long, now: Long) {
        val exchange = nextRequestId
        val remaining = CompanionDeviceParameterPages.DEADLINE_MILLIS - (now - startedAt)
        val profile = configurationInfo?.minorVersion ?: return finishStatusRefresh()
        if (!canRefreshStatus() || gattLease?.deviceParametersSupported != true ||
            exchange !in 1..0xffff_ffffL || now < startedAt || remaining <= 0 ||
            // I-523: a slow first page leaves the board no time for the second; the next reading asks again.
            (read.firstPage != null && remaining < PARAMETER_SECOND_PAGE_MILLIS) ||
            (profile == CompanionAuthorityCodec.PROFILE && !currentPacketAuthority())
        ) return finishStatusRefresh()
        val encoded = CompanionConfigurationCodec.encodeFrame(CompanionConfigurationFrame(
            CompanionDeviceParameterPages.REQUEST, activeSessionNonce.toUInt(), exchange.toUInt(),
            CompanionDeviceParameterPages.request(read.firstExchange), profile,
        ), allowProfile06 = packetV1Enabled) ?: return finishStatusRefresh()
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        // I-523: each page is waited for on its own. The board works on a request for up to 5 s; giving the slot away
        // sooner sent the next request to a busy board, which refused it.
        writeStatusRefresh(PendingStatusRefresh(exchange, startedAt, parameters = read), encoded,
            BOARD_REQUEST_TIMEOUT_MILLIS)
    }

    private fun acceptDeviceParameterPage(frame: CompanionConfigurationFrame) {
        val ready = state as? BleRuntimeState.Ready ?: return
        val pending = pendingStatusRefresh ?: return
        val read = pending.parameters ?: return
        if (frame.sessionNonce.toLong() != activeSessionNonce || frame.exchangeId.toLong() != pending.exchangeId) return
        val now = confirmationClockMillis()
        if (now < pending.startedAtMillis ||
            now - pending.startedAtMillis >= CompanionDeviceParameterPages.DEADLINE_MILLIS
        ) return finishStatusRefresh() // Too old to show, but answered: the slot is free.
        if (!canRefreshStatus()) return finishStatusRefresh()
        val firstPage = read.firstPage
        val page = CompanionDeviceParameterPages.responsePage(frame.payload, if (firstPage == null) 0 else 1)
            ?: return finishStatusRefresh()
        if (firstPage == null) {
            requestParameterPage(ParameterRead(frame.exchangeId, page), pending.startedAtMillis, now)
            return
        }
        val record = CompanionDeviceParametersCodec.decode(firstPage + page)
        val previous = ready.session.deviceParameters?.snapshot
        if (record != null && (previous == null || record.sequence > previous.sequence)) {
            publish(BleRuntimeState.Ready(ready.session.copy(
                deviceParameters = BleDeviceParameterReading(record, pending.startedAtMillis, now,
                    previousRadio = previous?.radioCounters?.value),
            )))
            runCatching { deviceParameterObserver(record) }
        }
        if (pendingStatusRefresh === pending) finishStatusRefresh()
    }

    /** I-523: the command now out goes to a busy board again; its answer gets the full time from here. */
    private fun restartAnswerTimeout() {
        val refresh = pendingStatusRefresh
        if (refresh != null) {
            armStatusRefreshTimeout(refresh,
                if (refresh.parameters != null) BOARD_REQUEST_TIMEOUT_MILLIS else ACTION_RESULT_TIMEOUT_MILLIS)
            return
        }
        val action = pendingAction
        if (action != null) armActionTimeout(generation, action.exchangeId)
        else if (configurationSession?.pendingExchange() != null) armConfigurationTimeout(restart = true)
    }

    /** I-523: a board that stayed busy never took the command now out. It ends as unanswered; the link stays. */
    private fun commandNotTaken() {
        if (pendingStatusRefresh != null) {
            finishStatusRefresh()
            return
        }
        val session = configurationSession ?: return
        if (session.compatibilityNotTaken()) automaticCompatibilityPending = true
        else session.lost(session.pendingExchange() ?: return)
        armConfigurationTimeout()
        pumpAutomaticConfiguration()
    }

    private fun finishStatusRefresh() {
        pendingStatusRefresh = null
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        pumpAutomaticConfiguration()
        if (statusRefreshTimer == null) scheduleStatusRefresh(statusRefreshInterval())
    }

    /** Dedicated fixed-status lane: never falls back to a legacy/plaintext action. */
    @Synchronized
    fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: CompanionQuickStatus): Boolean {
        requireOwnerThread()
        if (benchQuickStatus) return submitBenchQuickStatus(recipient, status)
        if (benchTextPins != null || recipient !== quickStatusRecipient || !currentPacketAuthority()) return false
        // Reentrant provider calls cannot replace the selected recipient between these checks.
        if (recipient !== quickStatusRecipient) return false
        return submitActionInternal(CompanionActionRequest(CompanionActionKind.QUICK_STATUS, status), false)
    }

    /**
     * F6 bench (I-257): the status goes to the board at once, as before, and is kept in the conversation
     * history like a text, so it stays after the board's message window ends and the link drops. The trial
     * admits one status each way per board arm; a second one is refused and shows as its own entry.
     */
    private fun submitBenchQuickStatus(recipient: V1QuickStatusRecipient, status: CompanionQuickStatus): Boolean {
        val digit = status.wireValue.toString()
        val outbox = textOutbox
        if (outbox == null || outbox.unavailable || deliveringObserver || queryingPacketAuthority ||
            state !is BleRuntimeState.Ready || recipient !== quickStatusRecipient || textLaneBusy()) {
            return sendTextNow(recipient, digit)
        }
        val binding = currentTextBinding() ?: return false
        // A status that can't be saved is still sent: a safety status must not wait on phone storage.
        val id = outbox.recordSentStatus(textOutboxRecipient(binding), status) ?: return sendTextNow(recipient, digit)
        if (sendTextNow(recipient, digit, id)) return true
        // Never begun: nothing reached the board. A begun attempt is resolved by the conversation.
        if (outboxAttemptId != id) outbox.discardAttempt(id)
        publish(state)
        return false
    }

    @Synchronized
    fun quickStatusState(): V1QuickStatusState {
        requireOwnerThread()
        if (benchQuickStatus) {
            val recipient = carrierRecipient() ?: return V1QuickStatusState()
            return V1QuickStatusState(
                recipient,
                textConversation.received?.let(::decodeBenchStatus),
                textConversation.phase.takeIf { textConversation.currentAttachment },
            )
        }
        val recipient = quickStatusRecipient
        if (benchTextPins != null || state !is BleRuntimeState.Ready || !packetDelivery.available || recipient == null)
            return V1QuickStatusState()
        return V1QuickStatusState(recipient,
            packetDelivery.receivedStatus?.takeIf { it.currentAttachment }?.let { CompanionQuickStatus.fromWire(it.status) },
            packetDelivery.currentRequest?.takeIf { it.currentAttachment }?.phase)
    }

    /** The queue's local recipient token allows saving a message without granting send authority. */
    fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean {
        requireOwnerThread()
        if (benchQuickStatus || closed || deliveringObserver || queryingPacketAuthority) return false
        val outbox = textOutbox ?: return sendTextNow(recipient, text)
        val saved = outbox.enqueue(recipient, text)
        publish(state)
        return saved
    }

    private fun scheduleTextOutbox(delayMillis: Long? = null) {
        val outbox = textOutbox ?: return
        val wire = packetBinding?.wireBinding
        // F6 (I-257): the board carries only the four statuses; saved texts wait for a text link.
        if (benchQuickStatus || closed || state !is BleRuntimeState.Ready || outbox.unavailable || wire == null) {
            outboxTimer?.close()
            outboxTimer = null
            return
        }
        if (outboxTimer != null) return
        val delay = delayMillis ?: if (outboxBinding !== wire) 0L else outbox.nextDelayMillis() ?: return
        outboxTimer = scheduler.schedule(delay) {
            requireOwnerThread()
            outboxTimer = null
            pumpTextOutbox(outbox)
        }
    }

    private fun pumpTextOutbox(outbox: V1TextOutbox) {
        val binding = currentTextBinding() ?: return
        val recipient = quickStatusRecipient ?: return
        if (outboxBinding !== binding) {
            outboxBinding = binding
            outbox.bindRecipient(textOutboxRecipient(binding))
            publish(state)
            return
        }
        val delay = outbox.nextDelayMillis() ?: return
        if (delay > 0 || textLaneBusy() || packetOrigin?.terminal == false) {
            scheduleTextOutbox(maxOf(delay, 1_000L))
            return
        }
        val attempt = outbox.beginAttempt()
        if (attempt != null) {
            if (sendTextNow(recipient, attempt.text, attempt.id)) return
            // Any write which may have reached the board is resolved by the conversation instead.
            outbox.finishAttempt(attempt.id, V1TextOutboxResult.RETRYABLE)
        }
        publish(state)
    }

    private fun textOutboxRecipient(binding: io.github.nbjelanovic.otprotocol.CompanionAuthorityResponse): String {
        val digest = java.security.MessageDigest.getInstance("SHA-256")
        digest.update(binding.localIdentity)
        digest.update(binding.remoteIdentity)
        digest.update(java.nio.ByteBuffer.allocate(16).putLong(binding.group.toLong())
            .putLong(binding.membershipRevision.toLong()).array())
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    private fun finishTextOutboxAttempt() {
        val id = outboxAttemptId ?: return
        if (benchQuickStatus && textConversation.phase == BlePacketDeliveryPhase.NOT_SENT) {
            // I-257: a status is not queued for a retry; one that never reached the board leaves no entry.
            outboxAttemptId = null
            textOutbox?.discardAttempt(id)
            return
        }
        val result = when (textConversation.phase) {
            BlePacketDeliveryPhase.PROTECTED_PEER_ACK -> V1TextOutboxResult.SENT
            BlePacketDeliveryPhase.OUTCOME_UNKNOWN -> V1TextOutboxResult.UNCONFIRMED
            BlePacketDeliveryPhase.NOT_SENT -> V1TextOutboxResult.RETRYABLE
            BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION -> {
                if (textConversation.reason == 9 && !benchQuickStatus) V1TextOutboxResult.RETRYABLE else V1TextOutboxResult.FAILED
            }
            BlePacketDeliveryPhase.FAILED -> V1TextOutboxResult.FAILED
            else -> return
        }
        outboxAttemptId = null
        textOutbox?.finishAttempt(id, result)
    }

    // I-443 (2026-12-21 bench): the device takes one command at a time, the version check included. A status read sent
    // while the check was out was refused ("selected command refused kind=0x01 reason=1"), and the refusal ended the
    // link. The check holds the lane like any command; it is answered (or refused, by a device from before it) at once.
    private fun textLaneBusy() = textConversation.busy || pendingAction != null ||
        pendingStatusRefresh != null || packetReceiver.pendingRequest || packetReceiver.activeEvent != null ||
        configurationSession?.busy == true || groupConfirmationSession?.busy == true

    /** Text never supplies peer, identity, group, epoch or authority. */
    private fun sendTextNow(recipient: V1QuickStatusRecipient, text: String, outboxId: Long? = null): Boolean {
        if (deliveringObserver || queryingPacketAuthority || V1TextComposer.refusal(text) != null) return false
        val ready = state as? BleRuntimeState.Ready ?: return false
        val lease = gattLease ?: return false
        if (recipient !== quickStatusRecipient) return false
        val binding = currentTextBinding() ?: return false
        if (textLaneBusy()) return false
        val id = nextRequestId
        if (id !in 1..0xffff_ffffL || textOperation == ULong.MAX_VALUE) {
            retirePacket(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED, unknown = false); return false
        }
        val request = CompanionTextSend(CompanionTextReference(binding.nonce, binding.exchange, binding.sessionGeneration),
            id.toUInt(), binding.epoch, textOperation + 1uL, text)
        val encoded = CompanionTextCarrierCodec.encode(request, allowProfile06 = true) ?: return false
        if (benchQuickStatus) QUICK_STATUS_CARRIER_DOMAIN.copyInto(encoded, CARRIER_DOMAIN_OFFSET)
        if (currentTextBinding() !== binding || recipient !== quickStatusRecipient) return false
        if (!textConversation.begin(request)) return false
        outboxAttemptId = outboxId
        textHandedOff = false; nextRequestId = id + 1; textOperation = request.operation
        publish(BleRuntimeState.Ready(ready.session))
        if (currentTextBinding() !== binding || recipient !== quickStatusRecipient || textConversation.origin !== request) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown = false); return false
        }
        textHandedOff = true
        val written = try { lease.writeCommandWithResponse(encoded) } catch (_: Exception) { false }
        if (currentTextBinding() !== binding || !written) {
            retirePacket(if (written) BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED else BleRuntimeFailure.ACTION_WRITE_FAILED,
                unknown = textConversation.busy)
            return false
        }
        if (textConversation.busy) {
            val local = generation
            val timeout = if (benchTextPins == null) ACTION_RESULT_TIMEOUT_MILLIS else F7_TEXT_DELIVERY_TIMEOUT_MILLIS
            val timer = scheduler.schedule(timeout) {
                requireOwnerThread()
                if (accepts(local) && textConversation.origin === request && textConversation.busy)
                    retirePacket(BleRuntimeFailure.ACTION_RESULT_TIMEOUT, unknown = true)
            }
            if (accepts(local) && textConversation.origin === request && textConversation.busy) textTimeout = timer else timer.close()
        }
        return true
    }

    /** Copied UI hints only; each command and incoming record rechecks the actual current provider. */
    fun textState(): V1TextState {
        requireOwnerThread()
        // F6 (I-257): no typed text, but the saved statuses both ways stay in the history.
        if (benchQuickStatus && textOutbox == null) return V1TextState()
        val liveRecipient = carrierRecipient()
        val received = textConversation.received.takeIf { liveRecipient != null }
        val outbox = textOutbox
        if (outbox != null) {
            val queued = outbox.entries.map { entry ->
                entry to V1QueuedText(entry.text, when (entry.state) {
                    V1TextOutboxPhase.WAITING -> "Waiting"
                    V1TextOutboxPhase.IN_FLIGHT -> if (outboxAttemptId == entry.id &&
                        textConversation.phase == BlePacketDeliveryPhase.TRANSMISSION_COMPLETED) "Sent" else "Waiting"
                    // I-213, D-247: the acknowledgement comes from the other board, not the other phone;
                    // a text the phone never collects is lost when the board's message window ends.
                    V1TextOutboxPhase.SENT -> "Delivered to the device"
                    V1TextOutboxPhase.FAILED -> "Failed"
                    V1TextOutboxPhase.UNCONFIRMED -> "Delivery unconfirmed"
                })
            }
            // I-148: saved received texts stay shown without a live link; unsaved ones only while connected.
            val saved = outbox.received.takeUnless { outbox.unavailable }.orEmpty()
            val history = (queued.map { (entry, sent) ->
                entry.id to V1ConversationText(sent.text, sent.status, incoming = false, id = entry.id, atMillis = entry.atMillis)
            } + saved.map {
                it.id to V1ConversationText(it.text, "Received", incoming = true, id = it.id, atMillis = it.atMillis,
                    quickStatus = CompanionQuickStatus.fromWire(it.status))
            }).sortedBy { it.first }
            return V1TextState(
                recipient = outbox.recipient.takeUnless { benchQuickStatus },
                received = saved.lastOrNull()?.text ?: received.takeUnless { benchQuickStatus },
                queued = queued.map { it.second },
                queueUnavailable = outbox.unavailable,
                history = history.map { it.second },
                pause = outbox.pause.takeUnless { benchQuickStatus } ?: V1SendPauseState(),
            )
        }
        return V1TextState(liveRecipient, received, textConversation.phase,
            textConversation.reason, textConversation.currentAttachment && liveRecipient != null)
    }

    private fun carrierRecipient(): V1QuickStatusRecipient? {
        if (!deliveringObserver && !queryingPacketAuthority && packetBinding?.wireBinding != null) currentTextBinding()
        return quickStatusRecipient?.takeIf { state is BleRuntimeState.Ready && packetBinding?.wireBinding != null }
    }

    private fun decodeBenchStatus(text: String): CompanionQuickStatus? {
        val digit = text.singleOrNull()?.takeIf { it in '1'..'4' } ?: return null
        return CompanionQuickStatus.fromWire(digit - '0')
    }

    private fun currentTextBinding(): io.github.nbjelanovic.otprotocol.CompanionAuthorityResponse? {
        if (!currentPacketAuthority()) {
            if (packetBinding?.wireBinding != null) retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown = textConversation.busy)
            return null
        }
        val proof = packetBinding ?: return null
        val wire = proof.wireBinding ?: return null
        if (wire.isRefusal || wire.nonce != proof.nonce || wire.group != proof.group ||
            wire.deviceGeneration != proof.deviceGeneration || wire.sessionGeneration != proof.admittedSession) return null
        return wire
    }

    private fun armTextExpiry(proof: BlePacketAuthority, now: Long): Boolean {
        if (proof.wireBinding == null) return true
        if (now < 0 || now >= proof.expiresAtMillis) return false
        textExpiry?.close()
        val local = generation
        val timer = try { scheduler.schedule(proof.expiresAtMillis - now) {
            requireOwnerThread()
            if (accepts(local) && packetBinding === proof) {
                if (!currentPacketAuthority()) retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown = textConversation.busy)
                else if (!armTextExpiry(proof, confirmationClockMillis())) retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown = textConversation.busy)
            }
        } } catch (_: Exception) { return false }
        if (accepts(local) && packetBinding === proof) textExpiry = timer else timer.close()
        return accepts(local) && packetBinding === proof
    }

    private fun normalizeBenchDomain(value: ByteArray, expected: ByteArray, standard: ByteArray): ByteArray? {
        val end = CARRIER_DOMAIN_OFFSET + expected.size
        if (value.size < end || !value.copyOfRange(CARRIER_DOMAIN_OFFSET, end).contentEquals(expected)) return null
        return value.copyOf().also { standard.copyInto(it, CARRIER_DOMAIN_OFFSET) }
    }

    private fun acceptTextRecord(value: ByteArray) {
        val quickStatusEvent = benchQuickStatus && (value[6].toInt() and 255) == CompanionTextCarrierCodec.RECEIVED
        // Only quick-status data uses OTQS. Results and delivery retain the shared carrier.
        val carrier = if (quickStatusEvent) {
            normalizeBenchDomain(value, QUICK_STATUS_CARRIER_DOMAIN, TEXT_CARRIER_DOMAIN) ?: return
        } else value
        val record = CompanionTextCarrierCodec.decode(carrier, allowProfile06 = true) ?: return
        if (quickStatusEvent && (record !is CompanionTextReceived || decodeBenchStatus(record.text) == null)) return
        if (record is CompanionTextSend) return // Device input can never submit an Android command.
        val binding = currentTextBinding() ?: run {
            if (packetBinding != null) retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown = textConversation.busy)
            return
        }
        if (record.reference != CompanionTextReference(binding.nonce, binding.exchange, binding.sessionGeneration)) return
        val event = record is CompanionTextReceived || record is CompanionTextDelivery
        if (event) {
            if (record.exchange <= packetEventCursor) return
            if (packetEventCursor == UInt.MAX_VALUE || record.exchange != packetEventCursor + 1u) {
                retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION, unknown = true); return
            }
        }
        val receipt = when (record) {
            is CompanionTextResult -> record.receipt
            is CompanionTextDelivery -> record.receipt
            else -> 0uL
        }
        if (receipt != 0uL && receipt <= packetReceiptFloor && textConversation.receipt != receipt) return
        if (!textConversation.receive(record)) {
            if (textConversation.faulted) retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION, unknown = true)
            return
        }
        if (event) packetEventCursor = record.exchange
        if (receipt > packetReceiptFloor) packetReceiptFloor = receipt
        if (record is CompanionTextReceived) {
            // I-257: on the F6 link the record is a status digit; keep it as that status, not as text.
            if (quickStatusEvent) decodeBenchStatus(record.text)?.let {
                textOutbox?.receiveStatus(textOutboxRecipient(binding), it, record.messageId, record.counter)
            } else textOutbox?.receive(textOutboxRecipient(binding), record.messageId, record.counter, record.text)
        }
        if (!textConversation.busy) {
            textTimeout?.close()
            textTimeout = null
            finishTextOutboxAttempt()
        }
        val ready = state as? BleRuntimeState.Ready ?: return
        publish(BleRuntimeState.Ready(ready.session))
    }

    /**
     * Dedicated destructive authority. Presentation must obtain explicit confirmation before calling
     * this method; the generic action API can never submit a factory reset.
     */
    @Synchronized
    fun submitFactoryReset(): Boolean {
        requireOwnerThread()
        return submitActionInternal(
            CompanionActionRequest(CompanionActionKind.FACTORY_RESET),
            factoryResetAuthorized = true,
        )
    }

    private fun submitActionInternal(
        request: CompanionActionRequest,
        factoryResetAuthorized: Boolean,
    ): Boolean {
        // I-453: each check that turns the action away says which, by name (V1ActionRefusals).
        V1ActionRefusals.clear()
        val refuse = V1ActionRefusals::refuse
        if (deliveringObserver) return refuse(V1ActionGuard.APP_BUSY)
        val ready = state as? BleRuntimeState.Ready ?: return refuse(V1ActionGuard.NOT_CONNECTED)
        val lease = gattLease ?: return refuse(V1ActionGuard.NOT_CONNECTED)
        // I-443: one command at a time, the version check included (it is answered or refused at once).
        when {
            pendingAction != null -> return refuse(V1ActionGuard.ACTION_OUT)
            pendingStatusRefresh != null -> return refuse(V1ActionGuard.STATUS_READ)
            textConversation.busy -> return refuse(V1ActionGuard.TEXT_SENDING)
            configurationSession?.busy == true -> return refuse(V1ActionGuard.DEVICE_SETTINGS_BUSY)
            groupConfirmationSession?.busy == true -> return refuse(V1ActionGuard.GROUP_BUSY)
        }
        if (
            request.kind == CompanionActionKind.FACTORY_RESET &&
            (
                !factoryResetAuthorized ||
                    (ready.session.protocolInfo.capabilities and COMPANION_FACTORY_RESET_CAPABILITY) == 0
                )
        ) return refuse(V1ActionGuard.NOT_ALLOWED)
        val isPairing = request.kind == CompanionActionKind.START_ENROLLMENT
        val pairingDeadline = if (isPairing) {
            val now = confirmationClockMillis()
            val pairing = ready.session.boardPairing ?: return refuse(V1ActionGuard.PAIRING_UNAVAILABLE)
            if (pairing.isBusy(now)) return refuse(V1ActionGuard.PAIRING_UNDER_WAY)
            if (now < 0 || now > Long.MAX_VALUE - BOARD_PAIRING_WINDOW_MILLIS) return refuse(V1ActionGuard.APP_BUSY)
            now + BOARD_PAIRING_WINDOW_MILLIS
        } else null
        val isPacket = configurationInfo?.minorVersion == 6
        if (isPacket && (request.kind != CompanionActionKind.QUICK_STATUS ||
                !currentPacketAuthority() || packetReceiver.pendingRequest || packetReceiver.activeEvent != null)) {
            return refuse(V1ActionGuard.PACKET_PROFILE)
        }
        val requestId = nextRequestId
        if (requestId !in 1..0xffff_ffffL) {
            handleConnectionFailure(
                ready.session.companion,
                BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED,
                transient = true,
            )
            return refuse(V1ActionGuard.COUNTER_EXHAUSTED)
        }
        val effectiveRequest = if (request.kind == CompanionActionKind.FACTORY_RESET) {
            val receipt = facade.stageFactoryResetReceipt() ?: return false
            request.copy(factoryResetReceipt = receipt)
        } else {
            request
        }
        val payload = CompanionSemanticCodec.encodeActionRequest(effectiveRequest).value ?: run {
            if (effectiveRequest.kind == CompanionActionKind.FACTORY_RESET) {
                facade.clearPendingFactoryResetReceipt(effectiveRequest.factoryResetReceipt)
            }
            return false
        }
        val encoded = encodeNormalFragment(
            CompanionFragment(
                kind = CompanionFrameKind.ACTION_REQUEST,
                sessionNonce = ready.session.sessionNonce,
                exchangeId = requestId,
                payload = payload,
            ),
        ) ?: run {
            if (effectiveRequest.kind == CompanionActionKind.FACTORY_RESET) {
                facade.clearPendingFactoryResetReceipt(effectiveRequest.factoryResetReceipt)
            }
            return false
        }

        if (effectiveRequest.kind == CompanionActionKind.FACTORY_RESET) {
            // Once bytes are handed to Android, a false/timeout/disconnect result is ambiguous: the
            // device may still have durably accepted and executed the reset. Retain only the exact
            // ephemeral target needed to verify its later D1 boot; never infer completion here.
            factoryResetVerificationTarget = FactoryResetVerificationTarget(
                effectiveRequest.factoryResetReceipt,
                ready.session.companion,
            )
        }
        if (isPacket) {
            if (!currentPacketAuthority()) return false
            val detail = checkNotNull(request.quickStatus).wireValue
            if (!packetReceiver.registerRequest(requestId.toUInt(), detail)) return false
            packetOrigin = PacketOrigin(requestId.toUInt(), detail)
            packetDelivery=packetDelivery.copy(currentRequest=BlePacketRequestObservation(
                BlePacketRequestReference(packetProjectionScope,generation,ready.session.sessionNonce.toUInt(),
                    requestId.toUInt(),checkNotNull(packetBinding).deviceGeneration),detail,
                BlePacketDeliveryPhase.AWAITING_ACCEPTANCE))
        }
        // Consume an ID before handing bytes to the platform because a false return can still be uncertain.
        nextRequestId = requestId + 1
        val correlationRequest = if (isPairing) {
            // Role and code are required only in the outgoing record. The reply echoes neither.
            effectiveRequest.copy(enrollmentRole = null, pairingCode = 0)
        } else effectiveRequest
        val pending = PendingAction(requestId, correlationRequest, pairingDeadline)
        pendingAction = pending
        if (isPairing) {
            publish(BleRuntimeState.Ready(ready.session.copy(boardPairing = BoardPairingState.Waiting)))
            if (pendingAction !== pending || gattLease !== lease) return false
        }
        if(isPacket) publish(BleRuntimeState.Ready(ready.session.copy(lastActionResult=null)))
        if (isPacket && !currentPacketAuthority()) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED, unknown=false)
            return false
        }
        val submittedOrigin=if(isPacket) packetOrigin else null
        if (isPacket) submittedOrigin?.handedOff=true
        if (isPairing) {
            // Every handed-off attempt owns its result fence, including refusal or uncertain write.
            pairingOrigin = PairingOrigin(pending.exchangeId, ready.session.sessionNonce)
            lastPairingResult = null
            directChatStore.boardPairStarted()
        }
        val written = if (isPacket || isPairing) {
            try { lease.writeCommandWithResponse(encoded) } catch (_: Exception) { false }
        } else lease.writeCommandWithResponse(encoded)
        if (isPacket && (!currentPacketAuthority() || !written)) {
            // A synchronous accepted response/event cannot be undone by a false platform return.
            retirePacket(if(written) BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED else BleRuntimeFailure.ACTION_WRITE_FAILED,
                unknown=submittedOrigin?.terminal != true)
            return false
        }
        if (isPairing && pendingAction !== pending) return written
        if (!written) {
            if (effectiveRequest.kind == CompanionActionKind.FACTORY_RESET) {
                // A synchronous callback may already have published the authoritative admitted or
                // rejected state. Only classify uncertainty while this exact request is still pending.
                if (pendingAction?.exchangeId == requestId && state is BleRuntimeState.Ready) {
                    factoryResetNotVerified(
                        ready.session.companion,
                        FactoryResetNotVerifiedReason.REQUEST_WRITE_UNCERTAIN,
                        canRetryVerification = true,
                    )
                }
            } else {
                pendingAction = null
                failAndRelease(BleRuntimeFailure.ACTION_WRITE_FAILED)
            }
            return false
        }
        if (
            effectiveRequest.kind == CompanionActionKind.FACTORY_RESET &&
            pendingAction?.exchangeId == requestId &&
            state is BleRuntimeState.Ready
        ) {
            publish(BleRuntimeState.FactoryResetRequesting(ready.session))
        }
        if (
            pendingAction?.exchangeId == requestId &&
            (state is BleRuntimeState.Ready || state is BleRuntimeState.FactoryResetRequesting)
        ) {
            armActionTimeout(generation, requestId)
        }
        return true
    }

    @Synchronized
    override fun close() {
        requireOwnerThread()
        if (deliveringObserver) {
            deferControl(DeferredRuntimeControl.CLOSE)
            return
        }
        closeNow()
    }

    private fun closeNow() {
        if (closed) return
        closed = true
        lifecycleActive = false
        releaseBluetoothPowerWatcher()
        savedBoardRetryEligible = false
        closeSavedBoardRetryTimer()
        closePhoneSignalTimer()
        diagnosticsActive = false
        selected = null
        factoryResetVerificationTarget = null
        invalidateAndRelease()
        authorizationClaim = null
        observer = null
        state = BleRuntimeState.Closed
    }

    @Synchronized
    private fun onScanEvent(
        callbackGeneration: Long,
        candidates: LinkedHashMap<String, BleDiscoveredCompanion>,
        event: BleScanEvent,
    ) {
        requireOwnerThread()
        if (deliveringObserver) return
        if (!accepts(callbackGeneration) || state !is BleRuntimeState.Scanning) return
        when (event) {
            is BleScanEvent.Candidate -> {
                val candidate = event.companion
                if (
                    candidate.endpointToken.isBlank() ||
                    candidate.endpointToken.length > MAX_ENDPOINT_TOKEN_CHARS ||
                    candidate.publicLabel.isBlank() ||
                    candidate.publicLabel.length > MAX_PUBLIC_LABEL_CHARS ||
                    (!candidates.containsKey(candidate.endpointToken) && candidates.size >= MAX_DISCOVERED_COMPANIONS)
                ) return
                candidates[candidate.endpointToken] = candidate.copy()
                publish(BleRuntimeState.Scanning(candidates.values.toList()))
            }
            is BleScanEvent.FactoryResetReceiptObserved -> Unit
            BleScanEvent.Complete -> {
                scanLease?.close()
                scanLease = null
                publish(BleRuntimeState.ScanComplete(candidates.values.toList()))
            }
            is BleScanEvent.Failed -> {
                scanLease?.close()
                scanLease = null
                candidates.clear()
                publish(BleRuntimeState.Failed(when (event.setupLabelIssue) {
                    BleSetupLabelIssue.AMBIGUOUS -> BleRuntimeFailure.SETUP_LABEL_AMBIGUOUS
                    BleSetupLabelIssue.CHANGED -> BleRuntimeFailure.SETUP_LABEL_CHANGED
                    null -> BleRuntimeFailure.SCAN_START_FAILED
                }))
            }
        }
    }

    @Synchronized
    private fun onReturningOwnerScanEvent(
        callbackGeneration: Long,
        candidates: LinkedHashMap<String, BleDiscoveredCompanion>,
        event: BleScanEvent,
        periodicCycle: Boolean,
    ) {
        requireOwnerThread()
        if (deliveringObserver) return
        if (!accepts(callbackGeneration) || state !== BleRuntimeState.FindingReturningOwner) return
        when (event) {
            is BleScanEvent.Candidate -> {
                val candidate = event.companion
                if (
                    candidate.endpointToken.isBlank() ||
                    candidate.endpointToken.length > MAX_ENDPOINT_TOKEN_CHARS ||
                    candidate.publicLabel.isBlank() ||
                    candidate.publicLabel.length > MAX_PUBLIC_LABEL_CHARS
                ) return
                candidates[candidate.endpointToken] = candidate.copy()
                if (candidates.size > 1) {
                    selected = null
                    scanLease?.close()
                    scanLease = null
                    publish(BleRuntimeState.Failed(BleRuntimeFailure.RETURNING_OWNER_AMBIGUOUS))
                }
            }
            is BleScanEvent.FactoryResetReceiptObserved -> Unit
            BleScanEvent.Complete -> {
                scanLease?.close()
                scanLease = null
                val candidate = candidates.values.singleOrNull()
                if (candidate == null) {
                    val remembered = selected
                    if (periodicCycle && remembered != null) {
                        handleConnectionFailure(remembered, BleRuntimeFailure.CONNECTION_START_FAILED, transient = true)
                    } else {
                        selected = null
                        publish(BleRuntimeState.Idle)
                    }
                } else {
                    // One bonded board advertising the saved-board service: this owner retries it.
                    savedBoardSeen = true
                    beginReturningOwnerConnection(candidate, isReconnect = periodicCycle)
                }
            }
            is BleScanEvent.Failed -> {
                scanLease?.close()
                scanLease = null
                val remembered = selected
                if (periodicCycle && remembered != null && event.failure in
                    listOf(BleGattFailure.TRANSIENT_LINK, BleGattFailure.PLATFORM_FAILURE)) {
                    handleConnectionFailure(remembered, BleRuntimeFailure.SCAN_START_FAILED, transient = true)
                } else {
                    selected = null
                    publish(BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED))
                }
            }
        }
    }

    private fun beginConnection(
        companion: BleDiscoveredCompanion,
        isReconnect: Boolean,
        purpose: BleConnectionPurpose,
    ) {
        if (!lifecycleActive || closed) return
        val priorConnectionDiagnostic =
            (state as? BleRuntimeState.Reconnecting)?.connectionDiagnostic
        invalidateAndRelease()
        val preflight = facade.preflight()
        if (!preflight.isReady) {
            val claim = authorizationClaim
            if (claim != null && (!claim.automaticReturningOwner || claim.pendingReported || claim.terminal)) {
                finishAuthorizationTransportFailure(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE)
            } else {
                // No wire claim started: retain the phone blocker so the existing owner retry can recover.
                if (claim?.automaticReturningOwner == true) {
                    authorizationClaim = null
                    selected = null
                }
                publish(BleRuntimeState.Blocked(preflight.blocker!!))
            }
            return
        }
        val callbackGeneration = nextGeneration() ?: return
        clearSessionState()
        // A first-use scan match belongs only to this exact connection attempt.
        matchedSetupLabel = if (purpose == BleConnectionPurpose.INITIAL_AUTHORIZATION)
            V1SetupLabel.create(companion.publicLabel) else null
        val events: (BleGattEvent) -> Unit = { event -> onGattEvent(callbackGeneration, companion, purpose, event) }
        gattEvents = events
        val lease = facade.createConnection(companion.endpointToken, purpose, events)
        if (lease == null) {
            handleConnectionFailure(
                companion,
                BleRuntimeFailure.CONNECTION_START_FAILED,
                transient = isReconnect,
                connectionDiagnostic = BleConnectionDiagnostic.LEASE_UNAVAILABLE,
            )
            return
        }
        gattLease = lease
        publish(
            if (isReconnect) {
                BleRuntimeState.Reconnecting(
                    companion,
                    reconnectAttempt.coerceAtLeast(1),
                    maximumReconnectAttempts,
                    priorConnectionDiagnostic,
                    periodic = periodicReconnect,
                )
            } else {
                BleRuntimeState.Connecting(companion)
            },
        )
        if (!accepts(callbackGeneration) || gattLease !== lease) return
        if (!lease.start()) {
            if (gattLease === lease) {
                lease.close()
                gattLease = null
            }
            if (
                generation == callbackGeneration &&
                (state is BleRuntimeState.Connecting || state is BleRuntimeState.Reconnecting)
            ) {
                handleConnectionFailure(
                    companion,
                    BleRuntimeFailure.CONNECTION_START_FAILED,
                    transient = true,
                    connectionDiagnostic = BleConnectionDiagnostic.START_REJECTED,
                )
            }
        }
    }

    /**
     * A saved bond removes the PIN/pairing step, but it does not replace the device-authoritative
     * application claim required for each fresh GATT session. Keep that claim internal so a
     * returning owner reconnects without UI interaction while using the same protected wire path
     * as first authorization.
     */
    private fun beginReturningOwnerConnection(
        companion: BleDiscoveredCompanion,
        isReconnect: Boolean,
    ) {
        if (authorizationClaim != null || authorizationOperationCounter == Long.MAX_VALUE) {
            selected = null
            publish(BleRuntimeState.Failed(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED))
            return
        }
        retryDiscoveryRoute = DiscoveryRoute.RETURNING_OWNER
        authorizationOperationCounter += 1
        val operationId = authorizationOperationCounter
        authorizationClaim = RuntimeAuthorizationClaim(
            operationId = operationId,
            companion = companion,
            purpose = DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE,
            publicOperationToken = "returning-owner-$operationId",
            observer = {},
            automaticReturningOwner = true,
            started = true,
        )
        selected = companion
        if (!isReconnect) {
            reconnectAttempt = 0
            periodicReconnect = false
        }
        beginConnection(
            companion,
            isReconnect = isReconnect,
            purpose = BleConnectionPurpose.EXISTING_OWNER,
        )
    }

    @Synchronized
    private fun onGattEvent(
        callbackGeneration: Long,
        companion: BleDiscoveredCompanion,
        purpose: BleConnectionPurpose,
        event: BleGattEvent,
    ) {
        requireOwnerThread()
        if (!accepts(callbackGeneration) || gattLease == null) return
        if (event is BleGattEvent.RemoteSignalRead) {
            // I-242: a measurement only. It never fails, advances or interrupts the link.
            if (!deliveringObserver && !deliveringAuthorizationObserver) acceptPhoneSignal(event.rssiDbm)
            return
        }
        if (event is BleGattEvent.StreamIndication || event is BleGattEvent.VersionCheckRefused ||
            event is BleGattEvent.CommandNotSupported || event is BleGattEvent.CommandDelayed ||
            event is BleGattEvent.CommandNotTaken) deviceHeard()
        if (event is BleGattEvent.VersionCheckRefused) {
            // #581 bench (2026-12-21, firmware 6e44e85f: "selected command refused kind=0x0d reason=3"): a device from
            // before the version check refuses it. It is served as before, at once (TRANSITION, D-353).
            if (state is BleRuntimeState.Ready && configurationSession?.compatibilityRefused() == true) {
                armConfigurationTimeout()
                pumpAutomaticConfiguration()
            }
            return
        }
        if (event is BleGattEvent.CommandNotSupported) {
            // OT-0632: the command now out is one this board doesn't have. Its feature is off for this connection,
            // the command ends as unanswered at once, and the link stays (never an authorization loss).
            if (state is BleRuntimeState.Ready && configurationSession?.commandNotSupported() == true) {
                armConfigurationTimeout()
                pumpAutomaticConfiguration()
            }
            return
        }
        if (event is BleGattEvent.CommandDelayed) {
            if (state is BleRuntimeState.Ready || state is BleRuntimeState.FactoryResetRequesting) restartAnswerTimeout()
            return
        }
        if (event is BleGattEvent.CommandNotTaken) {
            // An action the person made (pendingAction) keeps its own time limit.
            if (state is BleRuntimeState.Ready && pendingAction == null) commandNotTaken()
            return
        }
        if (deliveringAuthorizationObserver) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        if (deliveringObserver) return
        if (
            (event is BleGattEvent.Failed || event is BleGattEvent.Disconnected) &&
            handleFactoryResetTransportEnd(companion)
        ) return
        when (event) {
            BleGattEvent.GattOpened -> onGattOpened()
            BleGattEvent.ProfileReady -> onProfileReady(companion)
            is BleGattEvent.SecurityEstablished -> {
                if (purpose == BleConnectionPurpose.EXISTING_OWNER) {
                    failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
                } else {
                    onSecurity(companion, event.evidence)
                }
            }
            is BleGattEvent.MtuChanged -> onMtu(companion, event.mtu)
            is BleGattEvent.ProtocolInfoRead -> {
                if (purpose == BleConnectionPurpose.EXISTING_OWNER) {
                    failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
                } else {
                    onProtocolInfo(companion, event.value)
                }
            }
            is BleGattEvent.ProtectedProtocolInfoRead -> onProtectedProtocolInfo(companion, purpose, event.value)
            BleGattEvent.StreamIndicationsSubscribed -> onStreamSubscribed(companion)
            is BleGattEvent.StreamIndication -> onStreamValue(companion, event.value)
            is BleGattEvent.RemoteSignalRead, BleGattEvent.VersionCheckRefused, BleGattEvent.CommandNotSupported,
            BleGattEvent.CommandDelayed, BleGattEvent.CommandNotTaken -> Unit
            is BleGattEvent.Failed -> {
                val claimOwnsFailure = authorizationClaimOwnsFailure()
                val quietReconnect = !claimOwnsFailure && event.failure == BleGattFailure.AUTHORIZATION_REJECTED &&
                    quietAuthorizationReconnect()
                if (quietReconnect) {
                    // D-309 (I-270): the board dropped a request it couldn't serve in time and refuses this
                    // connection now. Reconnect once on a new connection; its requests start again there.
                    handleConnectionFailure(
                        companion,
                        BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE,
                        transient = true,
                        connectionDiagnostic = event.failure.connectionDiagnostic(),
                    )
                    pumpAutomaticConfiguration()
                    return
                }
                handleConnectionFailure(
                    companion,
                    if (claimOwnsFailure) {
                        BleRuntimeFailure.AUTHORIZATION_CONNECTION_LOST
                    } else when (event.failure) {
                        BleGattFailure.SECURITY_REJECTED -> BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED
                        BleGattFailure.BOND_REQUIRED -> BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED
                        BleGattFailure.AUTHORIZATION_REJECTED -> BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE
                        BleGattFailure.PERMISSION_REVOKED -> BleRuntimeFailure.CONNECTION_START_FAILED
                        BleGattFailure.PLATFORM_FAILURE -> BleRuntimeFailure.CONNECTION_START_FAILED
                        BleGattFailure.TRANSIENT_LINK -> BleRuntimeFailure.CONNECTION_START_FAILED
                    },
                    // I-604: when a working link goes away, Android can report the command on its way as failed before
                    // it reports the lost connection. That is a lost connection too.
                    transient = !claimOwnsFailure && (event.failure == BleGattFailure.TRANSIENT_LINK ||
                        (event.failure == BleGattFailure.PLATFORM_FAILURE && state is BleRuntimeState.Ready)),
                    connectionDiagnostic = event.failure.connectionDiagnostic(),
                )
            }
            BleGattEvent.Disconnected -> {
                val claimOwnsFailure = authorizationClaimOwnsFailure()
                val beforeReturningOwnerProfile =
                    purpose == BleConnectionPurpose.EXISTING_OWNER &&
                        (state is BleRuntimeState.Connecting || state is BleRuntimeState.Reconnecting)
                handleConnectionFailure(
                    companion,
                    if (claimOwnsFailure) {
                        BleRuntimeFailure.AUTHORIZATION_CONNECTION_LOST
                    } else {
                        BleRuntimeFailure.CONNECTION_START_FAILED
                    },
                    transient = !claimOwnsFailure,
                    connectionDiagnostic = if (beforeReturningOwnerProfile) {
                        BleConnectionDiagnostic.DISCONNECTED_BEFORE_PROFILE
                    } else {
                        null
                    },
                )
            }
        }
        pumpAutomaticConfiguration()
    }

    /**
     * D-309 (I-270): only a working connection (Ready) is reconnected quietly, and only once: a refusal on
     * the new connection, or another within [AUTHORIZATION_RECONNECT_WINDOW_MILLIS], shows the error.
     */
    private fun quietAuthorizationReconnect(): Boolean {
        if (state !is BleRuntimeState.Ready || maximumReconnectAttempts == 0 || !lifecycleActive) return false
        val now = confirmationClockMillis()
        val last = authorizationReconnectAt
        if (last != null && now >= last && now - last < AUTHORIZATION_RECONNECT_WINDOW_MILLIS) return false
        authorizationReconnectAt = now
        return true
    }

    private fun authorizationClaimOwnsFailure(): Boolean {
        val claim = authorizationClaim ?: return false
        return !claim.automaticReturningOwner || claim.pendingReported || claim.terminal
    }

    private fun onGattOpened() {
        if (
            gattOpenedObserved ||
            (state !is BleRuntimeState.Connecting && state !is BleRuntimeState.Reconnecting)
        ) return
        gattOpenedObserved = true
        armNegotiationTimeout(generation, null, INITIAL_GATT_PROFILE_TIMEOUT_MILLIS)
    }

    private fun onProfileReady(companion: BleDiscoveredCompanion) {
        if (state !is BleRuntimeState.Connecting && state !is BleRuntimeState.Reconnecting) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.PROTOCOL_INFO))
        if (!hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO)) return
        if (gattLease?.readProtocolInfo() != true) {
            failAndRelease(BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE)
        } else if (isPhase(BleNegotiationPhase.PROTOCOL_INFO)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.PROTOCOL_INFO)
        }
    }

    private fun onSecurity(companion: BleDiscoveredCompanion, evidence: BleSecurityEvidence) {
        if (state !is BleRuntimeState.Connecting && state !is BleRuntimeState.Reconnecting) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        if (!evidence.encrypted || !evidence.authenticatedBond) {
            failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
            return
        }
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (authorizationClaim != null) {
            authorizationSecurityEvidence = evidence
            publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.PROTOCOL_INFO))
            if (!hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO)) return
            if (gattLease?.readProtocolInfo() != true) {
                failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            } else if (isPhase(BleNegotiationPhase.PROTOCOL_INFO)) {
                armNegotiationTimeout(generation, BleNegotiationPhase.PROTOCOL_INFO)
            }
            return
        }
        if (!evidence.applicationAuthorized) {
            failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
            return
        }
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.ATT_MTU))
        if (!hasActiveGattPhase(BleNegotiationPhase.ATT_MTU)) return
        if (gattLease?.requestMtu(COMPANION_MINIMUM_ATT_MTU) != true) {
            failAndRelease(BleRuntimeFailure.MTU_NEGOTIATION_FAILED)
        } else if (isPhase(BleNegotiationPhase.ATT_MTU)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.ATT_MTU)
        }
    }

    private fun onMtu(companion: BleDiscoveredCompanion, mtu: Int) {
        val minimumMtu = authorizationProtocolInfo?.minimumNormalAttMtu ?: COMPANION_MINIMUM_ATT_MTU
        if (!isPhase(BleNegotiationPhase.ATT_MTU) || mtu < minimumMtu) {
            failAndRelease(BleRuntimeFailure.MTU_NEGOTIATION_FAILED)
            return
        }
        negotiatedMtu = mtu
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (authorizationClaim != null) {
            publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.STREAM_SUBSCRIPTION))
            if (!hasActiveGattPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) return
            if (gattLease?.subscribeStreamIndications() != true) {
                failAndRelease(BleRuntimeFailure.STREAM_SUBSCRIPTION_FAILED)
            } else if (isPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) {
                armNegotiationTimeout(generation, BleNegotiationPhase.STREAM_SUBSCRIPTION)
            }
            return
        }
        if (protocolInfo != null) {
            publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.STREAM_SUBSCRIPTION))
            if (!hasActiveGattPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) return
            if (gattLease?.subscribeStreamIndications() != true) {
                failAndRelease(BleRuntimeFailure.STREAM_SUBSCRIPTION_FAILED)
            } else if (isPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) {
                armNegotiationTimeout(generation, BleNegotiationPhase.STREAM_SUBSCRIPTION)
            }
            return
        }
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.PROTOCOL_INFO))
        if (!hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO)) return
        if (gattLease?.readProtocolInfo() != true) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
        } else if (isPhase(BleNegotiationPhase.PROTOCOL_INFO)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.PROTOCOL_INFO)
        }
    }

    private fun decodeNormalInfo(value: ByteArray): CompanionProtocolInfo? {
        val packet=if(packetV1Enabled) CompanionConfigurationCodec.decodeInfo(value,6,allowProfile06=true) else null
        val configuration=packet ?: CompanionConfigurationCodec.decodeInfo(value) ?: CompanionConfigurationCodec.decodeInfo(value,3) ?:
            CompanionConfigurationCodec.decodeInfo(value,CompanionPublicProfileCodec.PROFILE) ?:
            if(evaluationConfirmationEnabled) CompanionConfigurationCodec.decodeInfo(value,CompanionConfirmationCodec.PROFILE) else null
        configurationInfo=configuration
        return if(configuration!=null) CompanionProtocolInfo(capabilities=configuration.capabilities,
            maxFragmentCount=1) else CompanionProtocolCodec.decodeProtocolInfo(value).value
    }

    private fun requiredNormalCapabilities(): Int =
        if (configurationInfo?.minorVersion == CompanionConfirmationCodec.PROFILE) 0x07 else REQUIRED_ACTION_CAPABILITIES

    /** Only an explicitly opted-in, protected Ready evaluation profile can expose this adapter. */
    fun createGroupConfirmationSource(authority: V1GroupConfirmationAuthority): V1GroupConfirmationSource? {
        requireOwnerThread()
        val ready = state as? BleRuntimeState.Ready ?: return null
        if (!evaluationConfirmationEnabled || configurationInfo?.minorVersion != CompanionConfirmationCodec.PROFILE ||
            negotiatedMtu < COMPANION_MINIMUM_ATT_MTU || groupConfirmationSession != null) return null
        val callbackGeneration = generation
        val nonce = ready.session.sessionNonce
        val session = BleGroupConfirmationSession(authority, nonce.toUInt(),
            isCurrent = { accepts(callbackGeneration) &&
                (state as? BleRuntimeState.Ready)?.session?.sessionNonce == nonce &&
                configurationInfo?.minorVersion == CompanionConfirmationCodec.PROFILE },
            allocate = {
                if (deliveringObserver || state !is BleRuntimeState.Ready || pendingAction != null ||
                    pendingStatusRefresh != null || configurationSession?.busy == true || groupConfirmationSession?.busy == true ||
                    nextRequestId !in 1..0xffff_ffffL) null
                else nextRequestId.toUInt().also { nextRequestId++ }
            },
            send = { bytes ->
                val sent = gattLease?.writeCommandWithResponse(bytes) == true
                armGroupConfirmationTimeout()
                sent
            },
            clockMillis = confirmationClockMillis)
        groupConfirmationSession = session
        return session
    }

    private fun armGroupConfirmationTimeout() {
        groupConfirmationTimeout?.close()
        groupConfirmationTimeout = null
        val session = groupConfirmationSession ?: return
        val exchange = session.pendingExchange() ?: return
        val callbackGeneration = generation
        val lease = scheduler.schedule(6000) {
            requireOwnerThread()
            if (accepts(callbackGeneration) && groupConfirmationSession === session) session.lost(exchange)
        }
        if (accepts(callbackGeneration) && groupConfirmationSession === session && session.pendingExchange() == exchange)
            groupConfirmationTimeout = lease
        else lease.close()
    }

    private fun encodeNormalFragment(fragment: CompanionFragment): ByteArray? =
        if(configurationInfo!=null) CompanionConfigurationCodec.encodeFrame(CompanionConfigurationFrame(
            fragment.kind.wireValue,fragment.sessionNonce.toUInt(),fragment.exchangeId.toUInt(),fragment.payload,checkNotNull(configurationInfo).minorVersion),allowProfile06=packetV1Enabled)
        else CompanionProtocolCodec.encodeFragment(fragment).value

    private fun acceptPromotedNormalInfo(companion: BleDiscoveredCompanion,value: ByteArray) {
        val claim=authorizationClaim ?: return
        val decoded=decodeNormalInfo(value)
        if(decoded==null || (decoded.capabilities and requiredNormalCapabilities())!=requiredNormalCapabilities() ||
            negotiatedMtu<decoded.minimumAttMtu) return failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
        protocolInfo=decoded
        normalProfileConfirmedAfterPromotion=true
        // I-214: a device set up anew may be another device: its kept group texts are read as old news, not notified.
        // I-504: a saved device that reconnects goes through the same claim; its conversation stays.
        if (!claim.automaticReturningOwner) groupChatStore.newBoard()
        operationTimeoutLease?.close();operationTimeoutLease=null
        continueAfterAuthorizationPromotion(companion,claim)
    }

    fun readPublicProfile(): Boolean { requireOwnerThread(); return configurationOperation { it.readPublicProfile() } }

    /**
     * I-202 (2026-12-02 bench): a Join tapped while the board's status was being read, an action was out or a
     * background question held the lane was refused ("The group request could not start"). A tapped group action now
     * waits its turn and goes first once the lane is free (the refresh's end and each answer pump it).
     */
    fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean {
        requireOwnerThread()
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver }
            ?: return false
        if (action is V1BoardGroupAction.Join) groupJoinTicks = 0
        val laneHeld = pendingAction != null || pendingStatusRefresh != null || groupConfirmationSession?.busy == true
        if (!laneHeld) return configurationOperation { it.submitBoardGroupAction(action) }
        return session.submitBoardGroupAction(action, laneFree = false)
    }

    internal fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (state !is BleRuntimeState.Ready) return null
        val session = configurationSession ?: return null
        val binding = session.groupLocationBinding(group) ?: return null
        fun current(): Boolean {
            requireOwnerThread()
            return state is BleRuntimeState.Ready && configurationSession === session &&
                session.groupLocationBinding(group) == binding
        }
        return locationAuthority(binding, ::current)
    }

    /** Requirement 7: sharing this phone's position in one Ready chat outside a group. */
    internal fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? {
        requireOwnerThread()
        if (state !is BleRuntimeState.Ready || !directChatEnabled) return null
        val session = configurationSession ?: return null
        val binding = session.directLocationBinding(chat)
        if (binding == null) {
            // I-380: the chat is not Ready now (reconnecting, renewing its keys). Its sharing is still read and
            // can be turned off, by the chat's ID; turning it on or asking for a position needs the Ready chat.
            val key = session.directLocationKey(chat) ?: return null
            fun listed(): Boolean {
                requireOwnerThread()
                return state is BleRuntimeState.Ready && configurationSession === session &&
                    session.directLocationBinding(chat) == null && session.directLocationKey(chat) == key
            }
            return locationAuthority(key, null, ::listed)
        }
        fun current(): Boolean {
            requireOwnerThread()
            return state is BleRuntimeState.Ready && configurationSession === session &&
                session.directLocationBinding(chat) == binding
        }
        // D-324: a Request location the device took counts as a send that waits for an answer ("Not answering").
        return locationAuthority(binding.audience.key, binding, ::current) { directChatStore.model.requested(chat) }
    }

    /**
     * D-286 to D-291: the device keeps each chat's and group's sharing. A tap is kept until the link is free (one per
     * chat or group; a newer tap replaces an older one), so a busy moment never turns it away.
     */
    private fun locationAuthority(binding: LocationBinding, current: () -> Boolean): V1GroupLocationAuthority =
        locationAuthority(binding.audience.key, binding, current)

    private fun locationAuthority(key: V1LocationKey, binding: LocationBinding?, current: () -> Boolean,
        requested: () -> Unit = {}): V1GroupLocationAuthority {
        val board = object : LocationScopeBoard {
            override fun status(): V1LocationScopeStatus =
                if (current()) locationStaysOn.status(key) else V1LocationScopeStatus.UNKNOWN

            override fun shareOn(result: (CompanionLocationStatus?) -> Unit) {
                // I-380: turning sharing on names the exact Ready scope; without it nothing is asked.
                if (binding == null) return result(null)
                if (current()) locationStaysOn.turnedOn(key)
                queueLocation(key, CompanionLocationOperation.SHARE_ON, current) { status ->
                    // D-346: sharing with a person is remembered, so a new chat with them shares again by itself.
                    if (status == CompanionLocationStatus.OK) directPeer(key)?.let(V1RememberedSharing::remember)
                    result(status)
                }
            }

            override fun shareOff(): Boolean {
                if (!current()) return false
                locationStaysOn.turnedOff(key)
                // D-346: Stop sharing forgets the person.
                directPeer(key)?.let(V1RememberedSharing::forget)
                updatePhoneGps()
                // I-380: the tapped Stop waits in V1PendingStops until the device took it; this send is its first go.
                val waiting = V1PendingStops.claim(key)
                queueLocation(key, CompanionLocationOperation.SHARE_OFF, current) { status ->
                    waiting?.let { V1PendingStops.answered(it, key, status) }
                }
                return true
            }

            override fun request(result: (CompanionLocationStatus?) -> Unit) =
                if (key.kind != LocationAudienceKind.DIRECT || binding == null) result(null)
                else queueLocation(key, CompanionLocationOperation.REQUEST, current) { status ->
                    if (status == CompanionLocationStatus.OK) runCatching(requested)
                    result(status)
                }

            override fun refresh() {
                if (!current()) return
                locationStaysOn.refresh(key)
                pumpAutomaticConfiguration()
            }
        }
        return V1GroupLocationAuthority(binding, board, current)
    }

    private fun queueLocation(key: V1LocationKey, operation: CompanionLocationOperation, current: () -> Boolean,
        result: (CompanionLocationStatus?) -> Unit) {
        if (!current()) return result(null)
        locationCommands.queue(key, operation, result)
        pumpAutomaticConfiguration()
    }

    /**
     * Sends the oldest tap waiting for the lane. False: nothing went. Share off is never dropped while its chat or group
     * exists: a refused write, no answer or the device's "unavailable" sends it again [LOCATION_OFF_RETRY_MS] later.
     */
    private fun sendQueuedLocation(session: BleConfigurationSession): Boolean {
        val (key, queued) = locationCommands.take() ?: return false
        val off = queued.operation == CompanionLocationOperation.SHARE_OFF
        // An off for a key the device no longer lists is not lost silently: its sender hears "no answer" (I-380).
        fun again() { if (off && key in session.locationKeys()) locationCommands.again(key, queued) else if (off) queued.result(null) }
        val sent = session.sendLocation(key, queued.operation) { reply ->
            // No answer, or the device could not store the off yet ("unavailable"): it goes again. A refusal is final.
            if (off && (reply == null || reply.status == CompanionLocationStatus.UNAVAILABLE)) again()
            else queued.result(reply?.status)
        }
        if (!sent) { if (off) again() else queued.result(null) }
        return sent
    }

    /** The next automatic location command: this phone's fix, or a chat's or group's state. */
    private fun sendLocationWork(session: BleConfigurationSession): Boolean =
        when (val work = locationStaysOn.next(session.locationKeys())) {
            null -> false
            is V1LocationStaysOn.Work.State -> session.sendLocation(work.key, CompanionLocationOperation.STATE) {}
            is V1LocationStaysOn.Work.Phone -> gattLease?.immediateCommandAvailable == true &&
                session.sendPhonePosition(work.fix) {}
        }

    /**
     * D-287: this phone's GPS runs only while the device shares something and has said it has no GPS fix of its own.
     * The service hears the change, so it can add the location type to its foreground service.
     */
    private fun updatePhoneGps() {
        val source = phoneFixSource ?: return
        // Only the chats and groups that exist now count: one that went away never keeps the GPS on.
        val session = configurationSession?.takeIf { state is BleRuntimeState.Ready }
        locationStaysOn.retain(session?.locationKeys().orEmpty())
        val wanted = !closed && session != null && locationStaysOn.phoneWanted
        if (wanted && !phoneGpsRunning) {
            phoneGpsRunning = runCatching {
                source.start { latitude, longitude, capturedAtMs ->
                    requireOwnerThread()
                    locationStaysOn.phoneFix(latitude, longitude, capturedAtMs)
                    pumpAutomaticConfiguration()
                }
            }.getOrDefault(false)
        } else if (!wanted && phoneGpsRunning) {
            phoneGpsRunning = false
            runCatching { source.stop() }
        }
        // The service adds the location type only while the GPS really runs.
        val running = wanted && phoneGpsRunning
        if (running != phoneGpsWanted) {
            phoneGpsWanted = running
            runCatching { onPhoneGpsWanted(running) }
        }
    }

    /** Reads the chats' and groups' sharing every few seconds while any exist, and keeps the phone GPS in step. */
    private fun scheduleLocation() {
        if (locationTimer != null || closed || state !is BleRuntimeState.Ready) return
        // Only where this phone can feed its device (the service attached its GPS); screens ask by themselves.
        if (!locationStaysOn.rounds && !locationStaysOn.phoneWanted && locationCommands.isEmpty && !phoneGpsRunning) return
        val session = configurationSession ?: return
        val callbackGeneration = generation
        locationTimer = scheduler.schedule(LOCATION_TICK_MILLIS) {
            requireOwnerThread()
            locationTimer = null
            if (accepts(callbackGeneration) && configurationSession === session && state is BleRuntimeState.Ready) {
                updatePhoneGps()
                pumpAutomaticConfiguration()
                scheduleLocation()
            }
        }
    }

    /**
     * D-287: the phone's GPS for the device when it has no fix of its own. [onGpsWanted] hears when it starts and
     * stops being needed (the service adds or drops its location type).
     */
    internal fun attachPhoneLocation(source: V1PhoneFixSource, onGpsWanted: (Boolean) -> Unit = {}) {
        requireOwnerThread()
        check(state == BleRuntimeState.Inactive && phoneFixSource == null)
        phoneFixSource = source
        onPhoneGpsWanted = onGpsWanted
        locationStaysOn.rounds = true
    }

    fun boardGroupState(): V1BoardGroupState {
        requireOwnerThread()
        return if (state is BleRuntimeState.Ready) configurationSession?.boardGroupState() ?: V1BoardGroupState()
        else V1BoardGroupState()
    }
    fun writePublicProfile(name: String, visible: Boolean): Boolean { requireOwnerThread(); return settingsWrite(V1SettingsWrite.PublicProfile(name,visible)) }
    fun savePersonName(name: String, visible: Boolean?): Boolean { requireOwnerThread(); return settingsWrite(V1SettingsWrite.PersonName(name,visible)) }
    fun readRadioRegion(): Boolean { requireOwnerThread(); return configurationOperation { it.readRegion() } }
    fun writeRadioRegion(selectionId: Int): Boolean { requireOwnerThread(); return settingsWrite(V1SettingsWrite.Region(selectionId)) }
    fun readDeviceName(): Boolean { requireOwnerThread(); return configurationOperation { it.readName() } }
    fun writeDeviceName(value: String): Boolean {
        requireOwnerThread()
        val name=V1DeviceName.create(value) ?: return false
        return settingsWrite(V1SettingsWrite.DeviceName(name))
    }
    fun synchronizeDisplayTime(): Boolean { requireOwnerThread(); return settingsWrite(V1SettingsWrite.Clock) }
    /**
     * I-558 (2026-12-27 bench): two of three presses on Save name did nothing while the app was reading the device's
     * status or asking a background question. A save now waits its turn and goes once the lane is free; one that can't
     * go in [SETTINGS_WRITE_WAIT_MILLIS] fails and the screen says so.
     */
    private fun settingsWrite(write: V1SettingsWrite): Boolean {
        val session=configurationSession?.takeIf { state is BleRuntimeState.Ready && !deliveringObserver } ?: return false
        if(session.updateNeeded || session.settingsWriteOut) return false
        val laneHeld=pendingAction!=null || pendingStatusRefresh!=null || groupConfirmationSession?.busy==true
        if(!laneHeld && !session.busy) return configurationOperation { it.sendWrite(write) }
        if(!session.holdWrite(write)) return false
        settingsWriteTimeout?.close()
        val callbackGeneration=generation
        settingsWriteTimeout=scheduler.schedule(SETTINGS_WRITE_WAIT_MILLIS) {
            requireOwnerThread()
            if(accepts(callbackGeneration) && configurationSession===session) session.failWaitingWrite()
        }
        return true
    }
    private var settingsWriteTimeout: BleReconnectLease?=null
    /** I-558: the save the last link ended without, with its device. */
    private var unsavedSetting: Pair<String,V1SettingsWrite>?=null
    private var settingsDevice=""
    // Coalesce source-clock changes; queued work never steals an occupied action/configuration lane.
    /**
     * I-380: each waiting Stop whose chat (with that device, under its current keys) or group the device lists now is
     * queued (Share off goes first). It is let go only once the device answered it.
     */
    private fun sendPendingStops(session: BleConfigurationSession) {
        val due = V1PendingStops.due(directChatStore.model.rows.map { it.binding }, session.locationKeys())
        if (due.isEmpty()) return
        for ((id, key) in due) {
            locationStaysOn.turnedOff(key)
            locationCommands.queue(key, CompanionLocationOperation.SHARE_OFF) { status -> V1PendingStops.answered(id, key, status) }
        }
        updatePhoneGps()
    }

    /** The other device of the chat this direct location key belongs to; null for a group or an unknown chat. */
    private fun directPeer(key: V1LocationKey): ByteArray? =
        if (key.kind != LocationAudienceKind.DIRECT) null
        else directChatStore.model.rows.firstOrNull { V1PendingStops.directKey(it.binding) == key }?.binding?.peer

    /**
     * D-346: the chats (by location key and generation) whose remembered sharing was turned on on this link, and when a
     * refused one may go again. 2026-12-21 bench: a chat the other side started again kept its key, so keyed by the key
     * alone the share was never sent for the new chat; each new generation of a chat is a new chat here.
     */
    private val rememberedShareTried = HashMap<Pair<V1LocationKey, ULong>, Long>()

    /**
     * D-346 (I-431): a Ready chat with a person this phone shares with (remembered when sharing was turned on, kept
     * through End, D-335) gets Share on by itself, once per chat on this link, whatever screen is open: a chat set up
     * by a code, started again from Contacts, or started again by the other side (D-306). A Share on for a chat the
     * device already shares with changes nothing. A refusal ("not now") is tried again [REMEMBERED_SHARE_RETRY_MS]
     * later. A chat the device reports sharing with also remembers the person (sharing turned on before D-346).
     */
    private fun sendRememberedShares(session: BleConfigurationSession) {
        val keys = session.locationKeys()
        val now = confirmationClockMillis()
        for (chat in directChatStore.model.conversations) {
            if (!chat.composerEnabled) continue
            val key = V1PendingStops.directKey(chat.binding) ?: continue
            if (key !in keys) continue
            if (locationStaysOn.status(key).on && !V1PendingStops.waitingFor(chat.binding)) {
                V1RememberedSharing.remember(chat.binding.peer)
            }
            if (!V1RememberedSharing.shares(chat.binding.peer)) continue
            val tried = key to chat.generation
            if ((rememberedShareTried[tried] ?: Long.MIN_VALUE) > now) continue
            if (V1PendingStops.waitingFor(chat.binding)) continue  // a Stop the person tapped wins
            rememberedShareTried[tried] = Long.MAX_VALUE
            locationStaysOn.turnedOn(key)
            locationCommands.queue(key, CompanionLocationOperation.SHARE_ON) { status ->
                if (status != CompanionLocationStatus.OK) rememberedShareTried[tried] = confirmationClockMillis() +
                    REMEMBERED_SHARE_RETRY_MS
            }
        }
    }

    private fun pumpAutomaticConfiguration() {
        if(pumpingAutomaticConfiguration || deliveringObserver || state !is BleRuntimeState.Ready ||
            pendingAction!=null || pendingStatusRefresh!=null || groupConfirmationSession?.busy==true) return
        val session=configurationSession ?: return
        // D-352, I-443: the version check first, on a free lane, before any other configuration command.
        if (automaticCompatibilityPending) {
            if (session.busy) return
            automaticCompatibilityPending = false
            if (session.checkCompatibility()) {
                armConfigurationTimeout()
                return
            }
        }
        // I-453: a status read that waited for the lane goes before the next chat, group or location read. A location
        // tap the person made and the connection's first name and time reads still go first.
        if (statusRefreshWaiting && !locationCommands.ready() && !automaticNameReadPending && !automaticTimeSyncPending &&
            canRefreshStatus() && !textLaneBusy()) {
            requestStatusRefresh()
            if (pendingStatusRefresh != null) return
        }
        // D-352: once the version check says the app or the device must be updated, only the name and time reads
        // go on (the device still answers them); nothing else is sent.
        val updateNeeded = session.updateNeeded
        // I-380: a Stop sharing that waited for its chat goes as soon as the device lists the chat, whatever screen
        // is open (and after an app restart).
        if (!updateNeeded && !V1PendingStops.isEmpty()) sendPendingStops(session)
        if (!updateNeeded) sendRememberedShares(session)
        if (!updateNeeded && phoneGpsRunning) updatePhoneGps()
        if (session.busy || (!locationCommands.ready() && !locationStaysOn.due(session.locationKeys()) &&
                !session.groupSendWaiting && !session.groupActionWaiting && !session.settingsWriteWaiting &&
                !session.groupNearbyTapWaiting && !(session.groupNearbyWaiting && !joinGoesFirst(session)) &&
                !automaticNameReadPending && !automaticTimeSyncPending &&
                !automaticGroupReadPending && !groupChatDue && !session.groupMessagesWaiting && !session.serverChatsWaiting &&
                !session.groupReadHeld && !session.groupRereadDue && !(groupCheckDue && !joinGoesFirst(session)) && !(directChatEnabled && session.directGoesFirst(false)) &&
                !(session.groupLocationsPollable && !joinGoesFirst(session) && (groupLocationDue || session.groupLocationsWaiting)) &&
                !(directChatEnabled && (directChatDue || session.directWaiting)))) {
            scheduleGroupChat()
            scheduleDirectChat()
            scheduleLocation()
            return
        }
        pumpingAutomaticConfiguration=true
        try {
            while(configurationSession===session && state is BleRuntimeState.Ready && pendingAction==null &&
                pendingStatusRefresh==null && !session.busy && groupConfirmationSession?.busy!=true) {
                when {
                    session.updateNeeded -> when {
                        automaticNameReadPending -> { automaticNameReadPending=false;session.readName() }
                        automaticTimeSyncPending -> { automaticTimeSyncPending=false;session.synchronizeTime() }
                        else -> break
                    }
                    // A location tap (Share off above all) goes before any automatic question.
                    locationCommands.ready() -> if (!sendQueuedLocation(session) && !session.busy) continue
                    // I-331: a group text the person sent while the lane was held goes before any automatic question.
                    session.groupSendWaiting -> if (!session.sendWaitingGroupText() && !session.busy) break
                    // I-202: a group action the person tapped while the lane was held goes next.
                    session.groupActionWaiting -> if (!session.sendWaitingGroupAction() && !session.busy) break
                    // D-398: a search, a request to join or an answer the person tapped.
                    session.groupNearbyTapWaiting -> if (!session.pollGroupNearby() && !session.busy) continue
                    // I-558: a setting the person saved while the lane was held. One that could not go has failed.
                    session.settingsWriteWaiting -> {
                        val sent = session.sendWaitingWrite()
                        if (!session.settingsWriteWaiting) { settingsWriteTimeout?.close(); settingsWriteTimeout = null }
                        if (!sent && !session.busy) continue
                    }
                    // D-287: this phone's fix while the device has none, and each chat's and group's sharing.
                    locationStaysOn.due(session.locationKeys()) -> if (!sendLocationWork(session) && !session.busy) continue
                    automaticNameReadPending -> { automaticNameReadPending=false;session.readName() }
                    automaticTimeSyncPending -> { automaticTimeSyncPending=false;session.synchronizeTime() }
                    // I-511 (2026-12-25 bench): a chat restart waited 25 s behind the group reads after a reconnect.
                    // The start check and the restart's steps go first, and the chats' first reads before the first
                    // read of the groups; both are limited in time, so the groups are always read.
                    directChatEnabled && session.directGoesFirst(automaticGroupReadPending) -> {
                        if (session.directStartingAgain) directChatDue=false
                        if (!session.pollDirectFirst(automaticGroupReadPending) && !session.busy) continue
                    }
                    session.groupReadHeld -> { session.resumeGroupRead(); if (!session.busy) continue }
                    // Task 5: read the board's groups once per connection so the group chat can show.
                    automaticGroupReadPending -> {
                        automaticGroupReadPending=false
                        session.submitBoardGroupAction(V1BoardGroupAction.Refresh)
                    }
                    session.groupRereadDue -> if (!session.rereadGroups() && !session.busy) continue
                    groupChatDue || session.groupMessagesWaiting -> { groupChatDue=false;session.pollGroupMessages() }
                    // D-426: texts with a group's server, after the group's own.
                    session.serverChatsWaiting -> if (!session.pollServerChats() && !session.busy) continue
                    session.groupNearbyWaiting && !joinGoesFirst(session) ->
                        if (!session.pollGroupNearby() && !session.busy) continue
                    session.groupLocationsPollable && !joinGoesFirst(session) && (groupLocationDue || session.groupLocationsWaiting) -> {
                        groupLocationDue=false;session.pollGroupLocations()
                    }
                    groupCheckDue && !joinGoesFirst(session) -> { groupCheckDue=false;session.checkGroups() }
                    directChatEnabled && (directChatDue || session.directWaiting) -> {
                        directChatDue=false
                        if (!session.pollDirect() && !session.busy) break
                    }
                    else -> break
                }
                // Consume before sending, including an uncertain write: no automatic retry loop.
            }
            armConfigurationTimeout()
        } finally { pumpingAutomaticConfiguration=false }
        scheduleGroupChat()
        scheduleDirectChat()
        scheduleLocation()
    }
    private fun configurationOperation(operation: (BleConfigurationSession)->Boolean): Boolean {
        if(deliveringObserver || state !is BleRuntimeState.Ready || pendingAction!=null ||
            pendingStatusRefresh!=null || groupConfirmationSession?.busy==true) return false
        val session=configurationSession ?: return false
        // D-352: the app or the device must be updated first; the screens say so.
        if(session.updateNeeded) return false
        val result=operation(session)
        if(result) armConfigurationTimeout()
        pumpAutomaticConfiguration()
        return result
    }
    private fun initializeConfigurationSession() {
        val ready=state as? BleRuntimeState.Ready ?: return
        val info=configurationInfo ?: return
        if(!CompanionConfigurationCodec.transportCompatible(info,0x40,negotiatedMtu,148,148,true,allowProfile06=packetV1Enabled) ||
            !CompanionConfigurationCodec.transportCompatible(info,0x80,negotiatedMtu,148,148,true,allowProfile06=packetV1Enabled)) return
        val callbackGeneration=generation
        val nonce=ready.session.sessionNonce
        if(info.minorVersion==6 && !currentPacketAuthority(bind=true)) return
        val scope=nextConfigurationScope() ?: return
        val tokenBytes=ByteArray(16)
        repeat(8) { tokenBytes[it]=(scope shr (it*8)).toByte();tokenBytes[8+it]=(callbackGeneration shr (it*8)).toByte() }
        val token=V1SetupSessionToken.create(tokenBytes) ?: return
        val context=V1NameContext(scope,nextConfigurationScope() ?: return,nextConfigurationScope() ?: return,
            nextConfigurationScope() ?: return,callbackGeneration,nextConfigurationScope() ?: return,nonce.toUInt(),matchedSetupLabel,token)
        configurationSession=BleConfigurationSession(context,minorVersion=info.minorVersion,allowProfile06=packetV1Enabled,
            isCurrent={ accepts(callbackGeneration) && (state as? BleRuntimeState.Ready)?.session?.sessionNonce==nonce && (info.minorVersion!=6 || currentPacketAuthority()) },
            allocate={
                if(info.minorVersion==6 && !currentPacketAuthority() || nextRequestId !in 1..0xffff_ffffL) null else nextRequestId.toUInt().also { nextRequestId++ }
            },
            send={ bytes ->
                questionOut()
                if(info.minorVersion==6 && !currentPacketAuthority()) false
                else {
                    val sent=if(info.minorVersion==6) try { gattLease?.writeCommandWithResponse(bytes)==true } catch(_:Exception) { false } else gattLease?.writeCommandWithResponse(bytes)==true
                    if(info.minorVersion==6 && (!sent || !currentPacketAuthority())) {
                        retirePacket(BleRuntimeFailure.ACTION_WRITE_FAILED,unknown=true);false
                    } else sent
                }
            },
            groupChat = groupChatStore.takeIf { groupChatEnabled },
            onGroupReceived = { message -> onGroupChatReceived(message) },
            directChat = directChatStore.takeIf { directChatEnabled },
            onDirectReceived = { chat, message -> onDirectChatReceived(chat, message) },
            groupAdministratorKnown = groupAdministratorKnown,
            groupMembersRead = groupMembersRead,
            groupMembersKnown = groupMembersKnown,
            groupNameRead = groupNameRead,
            serverChat = serverChatStore.takeIf { groupChatEnabled },
            onServerReceived = { groupId, message -> onServerChatReceived(groupId, message) },
            groupsNearby = groupNearbyStore.takeIf { groupChatEnabled }?.also { it.connected(ready.session.companion.endpointToken) },
            appSide = appSide,
            sendImmediateLocation = { bytes ->
                questionOut()
                info.minorVersion == CompanionPublicProfileCodec.PROFILE &&
                    gattLease?.writeImmediateCommandWithResponse(bytes) == true
            },
            civilSample={ facade.displayTimeSample() },
            changed={ configuration ->
                val current=state as? BleRuntimeState.Ready
                if(accepts(callbackGeneration) && current?.session?.sessionNonce==nonce && (info.minorVersion!=6 || currentPacketAuthority()))
                    publish(BleRuntimeState.Ready(current.session.copy(configuration=configuration)))
            })
        val session=checkNotNull(configurationSession)
        settingsDevice=ready.session.companion.endpointToken
        unsavedSetting?.let { (device,write) -> if(device==settingsDevice) session.recallUnsaved(write) }
        unsavedSetting=null
        session.onLocationAnswer = { key, reply ->
            if (accepts(callbackGeneration) && configurationSession === session) {
                locationStaysOn.answered(key, reply)
                updatePhoneGps()
            }
        }
        automaticNameReadPending=true
        automaticTimeSyncPending=true
        automaticGroupReadPending=groupChatEnabled && info.minorVersion==CompanionPublicProfileCodec.PROFILE
        groupChatStore.available=null
        publish(BleRuntimeState.Ready(ready.session.copy(configuration=session.state)))
        if(!accepts(callbackGeneration) || configurationSession!==session || state !is BleRuntimeState.Ready) return
        val watcher=facade.watchDisplayTimeChanges {
            requireOwnerThread()
            if(accepts(callbackGeneration) && configurationSession===session && state is BleRuntimeState.Ready) {
                automaticTimeSyncPending=true
                pumpAutomaticConfiguration()
            }
        }
        if(accepts(callbackGeneration) && configurationSession===session) displayTimeChanges=watcher else watcher?.close()
        // D-352: the version check is the first configuration command on a profile 5 link; the others wait for its
        // answer. I-443: it goes from the pump, so it never overlaps a status read or an action still out.
        automaticCompatibilityPending=info.minorVersion==CompanionPublicProfileCodec.PROFILE
        pumpAutomaticConfiguration()
    }
    /**
     * The question now out gets its time limit once. I-599 (2026-12-29 bench): the page of an open request to join asks
     * for an update every two seconds, and each time the question already out got its full time again, so one that was
     * never answered held the lane for good. Only [restart] (a busy device, I-523) gives it more time.
     */
    private fun armConfigurationTimeout(restart: Boolean = false) {
        val session=configurationSession
        val exchange=session?.pendingExchange()
        if(!restart && configurationTimeout!=null && exchange!=null && exchange==configurationTimeoutExchange) return
        configurationTimeout?.close();configurationTimeout=null
        if(session==null || exchange==null) return
        configurationTimeoutExchange=exchange
        val callbackGeneration=generation
        configurationTimeout=scheduler.schedule(BOARD_REQUEST_TIMEOUT_MILLIS) {
            requireOwnerThread()
            configurationTimeout=null
            if(accepts(callbackGeneration) && configurationSession===session) {
                if(configurationInfo?.minorVersion==6 && !currentPacketAuthority()) {
                    retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=true);return@schedule
                }
                session.lost(exchange)
                // I-599: a read of the groups starts again by itself (I-454); that question needs its time limit too.
                armConfigurationTimeout()
                pumpAutomaticConfiguration()
            }
        }
    }

    /**
     * I-599: a question goes out now, or was refused by the phone. A device that is not heard at all for
     * [LINK_SILENT_MILLIS] while the app keeps asking has no working connection, whatever Android says.
     */
    private fun questionOut() {
        if (state !is BleRuntimeState.Ready || configurationInfo?.minorVersion != CompanionPublicProfileCodec.PROFILE) return
        silentQuestions++
        if (silenceTimer != null) return
        val callbackGeneration = generation
        silenceTimer = scheduler.schedule(LINK_SILENT_MILLIS) {
            requireOwnerThread()
            silenceTimer = null
            // One or two may be questions this device doesn't know. Several in a row are not.
            if (state is BleRuntimeState.Ready && accepts(callbackGeneration) && silentQuestions >= LINK_SILENT_QUESTIONS) {
                gattEvents?.invoke(BleGattEvent.Disconnected)
            }
        }
    }

    private fun deviceHeard() {
        silentQuestions = 0
        silenceTimer?.close()
        silenceTimer = null
    }

    private fun onProtocolInfo(companion: BleDiscoveredCompanion, value: ByteArray) {
        if (!isPhase(BleNegotiationPhase.PROTOCOL_INFO)) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        if (authorizationClaim?.promoted == true) {
            failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
            return
        }
        if (authorizationClaim != null) {
            acceptAuthorizationProtocolInfo(companion, value)
            return
        }
        val decoded = decodeNormalInfo(value)
        if (
            decoded == null ||
            configurationInfo?.minorVersion == CompanionConfirmationCodec.PROFILE ||
            (decoded.capabilities and requiredNormalCapabilities()) != requiredNormalCapabilities() ||
            decoded.maxFragmentPayloadBytes < COMPANION_STATUS_SNAPSHOT_BYTES ||
            negotiatedMtu < decoded.minimumAttMtu
        ) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            return
        }
        protocolInfo = decoded
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.STREAM_SUBSCRIPTION))
        if (!hasActiveGattPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) return
        if (gattLease?.subscribeStreamIndications() != true) {
            failAndRelease(BleRuntimeFailure.STREAM_SUBSCRIPTION_FAILED)
        } else if (isPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.STREAM_SUBSCRIPTION)
        }
    }

    private fun onProtectedProtocolInfo(
        companion: BleDiscoveredCompanion,
        purpose: BleConnectionPurpose,
        value: ByteArray,
    ) {
        if (!isPhase(BleNegotiationPhase.PROTOCOL_INFO)) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        if(authorizationClaim?.promoted == true) {
            acceptPromotedNormalInfo(companion,value)
            return
        }
        if (purpose == BleConnectionPurpose.EXISTING_OWNER && authorizationClaim == null) {
            acceptReturningOwnerProtocolInfo(companion, value)
            return
        }
        if (
            authorizationClaim == null ||
            (purpose != BleConnectionPurpose.INITIAL_AUTHORIZATION && purpose != BleConnectionPurpose.EXISTING_OWNER)
        ) {
            failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
            return
        }
        val decoded = CompanionAuthorizationProtocolInfoCodec.decode(value).value
        if (decoded == null) {
            val legacyProtocol = CompanionProtocolCodec.decodeProtocolInfo(value).value
            failAndRelease(
                if (legacyProtocol != null) {
                    BleRuntimeFailure.AUTHORIZATION_UNSUPPORTED
                } else {
                    BleRuntimeFailure.AUTHORIZATION_UNAVAILABLE
                },
            )
            return
        }
        acceptAuthorizationProtocolInfo(companion, value, deviceProtectedReadAccepted = true)
    }

    /** Legacy branch retained for configurations that expose the protected normal v0.0 record. */
    private fun acceptReturningOwnerProtocolInfo(companion: BleDiscoveredCompanion, value: ByteArray) {
        val decoded = decodeNormalInfo(value)
        if (
            decoded == null ||
            (decoded.capabilities and requiredNormalCapabilities()) != requiredNormalCapabilities() ||
            decoded.maxFragmentPayloadBytes < COMPANION_STATUS_SNAPSHOT_BYTES
        ) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            return
        }
        protocolInfo = decoded
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (negotiatedMtu > 0) {
            if (negotiatedMtu < decoded.minimumAttMtu) {
                failAndRelease(BleRuntimeFailure.MTU_NEGOTIATION_FAILED)
                return
            }
            publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.STREAM_SUBSCRIPTION))
            if (gattLease?.subscribeStreamIndications() != true) {
                failAndRelease(BleRuntimeFailure.STREAM_SUBSCRIPTION_FAILED)
            } else if (isPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) {
                armNegotiationTimeout(generation, BleNegotiationPhase.STREAM_SUBSCRIPTION)
            }
            return
        }
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.ATT_MTU))
        if (!hasActiveGattPhase(BleNegotiationPhase.ATT_MTU)) return
        if (gattLease?.requestMtu(COMPANION_MINIMUM_ATT_MTU) != true) {
            failAndRelease(BleRuntimeFailure.MTU_NEGOTIATION_FAILED)
        } else if (isPhase(BleNegotiationPhase.ATT_MTU)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.ATT_MTU)
        }
    }

    private fun acceptAuthorizationProtocolInfo(
        companion: BleDiscoveredCompanion,
        value: ByteArray,
        deviceProtectedReadAccepted: Boolean = false,
    ) {
        val decoded = CompanionAuthorizationProtocolInfoCodec.decode(value).value
        val evidence = authorizationSecurityEvidence
        if (
            decoded == null ||
            (!deviceProtectedReadAccepted && evidence == null) ||
            decoded.minimumNormalAttMtu < COMPANION_MINIMUM_ATT_MTU
        ) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            return
        }
        // This tracker admission names the device-enforced protected read directly. It does not
        // represent Android measuring encryption/MITM, and OS bond state alone cannot reach here.
        val provisionalEvidence = if (deviceProtectedReadAccepted) {
            CompanionAuthorizationProvisionalEvidence(
                transportGeneration = generation.toULong(),
                linkEncrypted = true,
                authenticatedBond = true,
                claimWireSupported = true,
            )
        } else {
            CompanionAuthorizationProvisionalEvidence(
                transportGeneration = generation.toULong(),
                linkEncrypted = evidence!!.encrypted,
                authenticatedBond = evidence.authenticatedBond,
                claimWireSupported = true,
            )
        }
        val trackerError = authorizationTracker.openProvisionalSession(
            provisionalEvidence,
            decoded.provisionalSessionNonce,
        )
        if (trackerError != CompanionAuthorizationWireError.NONE) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            return
        }
        authorizationTransportGeneration = generation
        authorizationProtocolInfo = decoded
        protocolInfo = CompanionProtocolInfo(
            capabilities = decoded.capabilities and COMPANION_KNOWN_CAPABILITY_MASK,
            maxFragmentPayloadBytes = decoded.maxFragmentPayloadBytes,
            minimumAttMtu = decoded.minimumNormalAttMtu,
            maxFragmentCount = decoded.maxFragmentCount,
            maxActiveControllers = decoded.maxActiveControllers,
        )
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.ATT_MTU))
        if (!hasActiveGattPhase(BleNegotiationPhase.ATT_MTU)) return
        if (gattLease?.requestMtu(decoded.minimumNormalAttMtu) != true) {
            failAndRelease(BleRuntimeFailure.MTU_NEGOTIATION_FAILED)
        } else if (isPhase(BleNegotiationPhase.ATT_MTU)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.ATT_MTU)
        }
    }

    private fun onStreamSubscribed(companion: BleDiscoveredCompanion) {
        if (!isPhase(BleNegotiationPhase.STREAM_SUBSCRIPTION)) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (authorizationClaim != null) {
            beginAuthorizationWireClaim(companion)
            return
        }
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.INITIAL_SNAPSHOT))
        if (hasActiveGattPhase(BleNegotiationPhase.INITIAL_SNAPSHOT)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.INITIAL_SNAPSHOT)
        }
    }

    private fun beginAuthorizationWireClaim(companion: BleDiscoveredCompanion) {
        if (authorizationClaim == null) return failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        val info = authorizationProtocolInfo ?: return failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        val exchangeId = firstRequestId
        val purpose = CompanionAuthorizationPurpose.AUTHORIZE_CONTROLLER
        val fragment = CompanionFragment(
            kind = CompanionFrameKind.AUTHORIZATION_CLAIM_START,
            sessionNonce = info.provisionalSessionNonce,
            exchangeId = exchangeId,
            payload = CompanionAuthorizationWireCodec.encodeClaimStart(CompanionAuthorizationClaimStart(purpose)),
        )
        if (authorizationTracker.begin(generation.toULong(), fragment) != CompanionAuthorizationWireError.NONE) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        val encoded = CompanionProtocolCodec.encodeFragment(fragment).value
            ?: return failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.AUTHORIZATION_CLAIM))
        if (!hasActiveGattPhase(BleNegotiationPhase.AUTHORIZATION_CLAIM)) return
        if (gattLease?.writeCommandWithResponse(encoded) != true) {
            failAndRelease(BleRuntimeFailure.ACTION_WRITE_FAILED)
        } else if (isPhase(BleNegotiationPhase.AUTHORIZATION_CLAIM)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.AUTHORIZATION_CLAIM)
        }
    }

    private fun beginBenchPacketAuthority(companion: BleDiscoveredCompanion) {
        val pins = benchTextPins ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        val lease = gattLease ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        val callbackGeneration = generation
        val exchange = maxOf(nextRequestId, firstRequestId + 1L)
        if (!hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO) ||
            negotiatedMtu < CompanionAuthorityCodec.MINIMUM_ATT_MTU ||
            !authorizationTracker.allowsNormalCompanionTraffic(callbackGeneration.toULong()) ||
            activeSessionNonce !in 1..0xffff_ffffL) {
            return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        }
        if (exchange !in 1..0xffff_fffdL) return failAndRelease(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED)

        val query = BlePacketAuthorityQuery(lease, callbackGeneration, activeSessionNonce.toUInt(), companion.endpointToken)
        val adapter = BlePacketAuthorityAdapter(this, confirmationClockMillis)
        val request = pins.begin(adapter, this, query, exchange.toUInt())
            ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        // An F6 bench record requires a proof from the quick-status firmware mode.
        if (benchQuickStatus) QUICK_STATUS_AUTHORITY_DOMAIN.copyInto(request, CARRIER_DOMAIN_OFFSET)
        if (!accepts(callbackGeneration) || gattLease !== lease ||
            !hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO) ||
            activeSessionNonce != query.nonce.toLong()) {
            adapter.invalidate(BlePacketAuthorityAdapter.Invalidation.LEASE_CHANGE)
            return
        }
        benchAuthority = adapter
        pendingBenchAuthority = query
        nextRequestId = exchange + 1L
        val written = try {
            lease.writeCommandWithResponse(request)
        } catch (_: Exception) {
            false
        }
        if (!accepts(callbackGeneration) || gattLease !== lease) return
        if (!written) return failAndRelease(BleRuntimeFailure.ACTION_WRITE_FAILED)
        if (pendingBenchAuthority === query) armNegotiationTimeout(callbackGeneration, BleNegotiationPhase.PROTOCOL_INFO)
    }

    private fun acceptBenchPacketAuthority(companion: BleDiscoveredCompanion, value: ByteArray) {
        val query = pendingBenchAuthority ?: return
        val lease = gattLease ?: return
        val claim = authorizationClaim ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        val adapter = benchAuthority ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        pendingBenchAuthority = null
        if (!hasActiveGattPhase(BleNegotiationPhase.PROTOCOL_INFO) || !claim.promoted ||
            !normalProfileConfirmedAfterPromotion || query.peer != companion.endpointToken ||
            query.lease !== lease || query.callbackGeneration != generation ||
            !authorizationTracker.allowsNormalCompanionTraffic(generation.toULong())) {
            return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        }
        val response = if (benchQuickStatus) {
            normalizeBenchDomain(value, QUICK_STATUS_AUTHORITY_DOMAIN, TEXT_AUTHORITY_DOMAIN)
                ?: return failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
        } else value
        adapter.complete(this, lease, generation, response)
        if (!accepts(query.callbackGeneration) || gattLease !== lease) return
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        continueAfterAuthorizationPromotion(companion, claim)
    }

    /** Authority belongs to the exact promoted GATT owner and current Packet observation. */
    private fun currentPacketAuthority(bind: Boolean = false, preReady: BleDiscoveredCompanion? = null): Boolean {
        if(!packetV1Enabled || configurationInfo?.minorVersion!=6 || deliveringObserver || queryingPacketAuthority) return false
        val expectedState=state
        val ready=state as? BleRuntimeState.Ready
        val companion=ready?.session?.companion ?: preReady ?: return false
        if(ready==null) {
            val negotiating=expectedState as? BleRuntimeState.Negotiating ?: return false
            if(negotiating.companion!=companion || negotiating.phase !in listOf(BleNegotiationPhase.PROTOCOL_INFO,BleNegotiationPhase.INITIAL_SNAPSHOT) ||
                packetBinding==null && authorizationClaim?.promoted!=true) return false
        }
        val nonce=ready?.session?.sessionNonce ?: activeSessionNonce
        if(nonce !in 1..0xffff_ffffL) return false
        val lease=gattLease ?: return false
        val local=generation
        if(!accepts(local)) return false
        val query=BlePacketAuthorityQuery(lease,local,nonce.toUInt(),companion.endpointToken)
        val provider = if (benchTextPins != null) benchAuthority ?: return false else packetAuthority
        queryingPacketAuthority=true
        val sampled=try { provider.current(query) to confirmationClockMillis() } catch(_:Exception) { null }
            finally { queryingPacketAuthority=false }
        val proof=sampled?.first ?: return false
        val now=sampled.second
        if(!accepts(local) || gattLease!==lease || state!==expectedState || activeSessionNonce!=query.nonce.toLong() ||
            proof.lease!==lease || proof.callbackGeneration!=local || proof.nonce!=query.nonce || proof.peer!=query.peer ||
            proof.group==0uL || proof.admittedSession==0uL || proof.deviceGeneration==0uL ||
            !proof.admitted || !proof.radioArmed || now < 0 || now>=proof.expiresAtMillis) return false
        val prior=packetBinding
        if(prior!=null) return prior==proof && packetReceiver.connected
        if(!bind) return false
        if(!packetReceiver.open(query.nonce,proof.deviceGeneration)) return false
        quickStatusRecipient=V1QuickStatusRecipient()
        packetBinding=proof
        if (packetReceiptGeneration != proof.deviceGeneration) { packetReceiptFloor = 0uL; packetReceiptGeneration = proof.deviceGeneration }
        packetEventCursor = 0u; textOperation = 0uL
        proof.wireBinding?.let { wire ->
            nextRequestId = maxOf(nextRequestId, wire.exchange.toLong() + 1L)
            textConversation.attach(wire)
        }
        if (!armTextExpiry(proof, now) || !accepts(local) || packetBinding !== proof || gattLease !== lease || state !== expectedState) return false
        packetDelivery=packetDelivery.copy(available=true)
        return true
    }

    private fun retirePacket(reason: BleRuntimeFailure, unknown: Boolean) {
        if(unknown) {
            packetRadioState=packetRadioState.copy(outcomeUnknown=true)
            if(packetOrigin?.terminal!=true) updatePacketPhase(BlePacketDeliveryPhase.OUTCOME_UNKNOWN)
        }
        if(closed) return
        // Retirement releases only Android BLE ownership; there is no radio-stop command.
        failAndRelease(reason)
    }

    fun cancelPacketOperation(): Boolean {
        requireOwnerThread()
        if(deliveringObserver || queryingPacketAuthority || configurationInfo?.minorVersion!=6 || packetOrigin==null || packetOrigin?.terminal==true && packetOrigin?.result!=null) return false
        retirePacket(BleRuntimeFailure.ACTION_RESULT_TIMEOUT,unknown=packetOrigin?.handedOff==true && packetOrigin?.terminal!=true)
        return true
    }

    private fun armPacketTimeout(origin: PacketOrigin) {
        packetTimeout?.close()
        val local=generation
        val timer=scheduler.schedule(ACTION_RESULT_TIMEOUT_MILLIS) {
            requireOwnerThread()
            if(accepts(local) && packetOrigin===origin && !origin.terminal)
                retirePacket(BleRuntimeFailure.ACTION_RESULT_TIMEOUT,unknown=true)
        }
        if(accepts(local) && packetOrigin===origin && !origin.terminal) packetTimeout=timer else timer.close()
    }

    private fun updatePacketPhase(phase: BlePacketDeliveryPhase) {
        val current=packetDelivery.currentRequest ?: return
        if(packetOrigin==null || !current.currentAttachment) return
        packetDelivery=packetDelivery.copy(currentRequest=current.copy(phase=phase))
    }

    private fun acceptPacketEvent(value: ByteArray) {
        // Decode first for structure only: no generation bootstrap or state allocation from input.
        val copied=value.copyOf()
        val record=CompanionRadioEventCodec.decodeRecord(copied,allowProfile06=true) ?: return
        if(!currentPacketAuthority()) {
            if(packetBinding!=null) retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=packetOrigin?.handedOff==true)
            return
        }
        if (record.eventId <= packetEventCursor) return
        if (packetBinding?.wireBinding != null && (packetEventCursor == UInt.MAX_VALUE || record.eventId != packetEventCursor + 1u)) {
            retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION, unknown = true); return
        }
        if (record.event.kind in 1..2 && record.event.receipt <= packetReceiptFloor && record.event.receipt != packetReceiver.activeEvent?.receipt) return
        val terminalsBefore=packetReceiver.terminalCount
        if(!packetReceiver.accept(copied)) return
        val event=record.event
        packetEventCursor = record.eventId
        if (event.kind in 1..2 && event.receipt > packetReceiptFloor) packetReceiptFloor = event.receipt
        val insertedTerminal=event.kind==2 || event.kind==1 && event.state in listOf(3,5,6)
        packetDelivery=packetDelivery.copy(observationGap=packetDelivery.observationGap || event.kind==4 ||
            insertedTerminal && terminalsBefore==16)
        if(event.kind==1) updatePacketPhase(when(event.state) {
            1 -> BlePacketDeliveryPhase.QUEUE_ACCEPTED
            2 -> BlePacketDeliveryPhase.TRANSMISSION_COMPLETED
            3 -> BlePacketDeliveryPhase.PROTECTED_PEER_ACK
            5 -> BlePacketDeliveryPhase.FAILED
            else -> BlePacketDeliveryPhase.OUTCOME_UNKNOWN
        })
        // D-276: only quick statuses use this lane; the other device's acknowledgement lifts a send pause.
        if(event.kind==1 && event.state==3 && packetOrigin!=null &&
            packetDelivery.currentRequest?.phase==BlePacketDeliveryPhase.PROTECTED_PEER_ACK) textOutbox?.statusAcknowledged()
        if(event.kind==2) {
            packetDelivery=packetDelivery.copy(receivedStatus=BlePacketReceivedObservation(event.detail))
            // Task 3: keep it in the conversation history (with its time), like a received text.
            val received=CompanionQuickStatus.fromWire(event.detail)
            val wire=packetBinding?.wireBinding
            if(received!=null && wire!=null) textOutbox?.receiveStatus(textOutboxRecipient(wire),received)
        }
        if(event.kind==1) packetOrigin?.observed=true
        if(event.kind==1 && event.state in listOf(3,5,6)) {
            packetOrigin?.terminal=true;packetTimeout?.close();packetTimeout=null
        }
        packetRadioState=packetRadioState.copy(lastEvent=event,terminalEvents=packetReceiver.terminalEvents(),
            eventId=record.eventId,outcomeUnknown=packetRadioState.outcomeUnknown || packetReceiver.deliveryUnknown)
        if(event.kind in listOf(3,4)) {
            retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION,unknown=true)
            return
        }
        val ready=state as? BleRuntimeState.Ready ?: return
        publish(BleRuntimeState.Ready(ready.session))
    }

    private fun onStreamValue(companion: BleDiscoveredCompanion, value: ByteArray) {
        val configurationFrame = configurationInfo?.let {
            CompanionConfigurationCodec.decodeFrame(value, it.minorVersion, allowProfile06 = packetV1Enabled)
        }
        // #581 review: a version check answer this app can't read (a later version byte, an unknown status) comes from
        // a device newer than this app. It means "Update the MeshTrail app" for the command it answers, never a
        // dropped link; one that answers nothing of ours is ignored.
        if (configurationFrame == null && configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE &&
            state is BleRuntimeState.Ready) {
            val envelope = CompanionConfigurationCodec.decodeEnvelope(value, CompanionPublicProfileCodec.PROFILE)
            if (envelope?.kind == CompanionCompatibilityCodec.RESPONSE_KIND) {
                val session = configurationSession
                if (envelope.sessionNonce.toLong() == (state as? BleRuntimeState.Ready)?.session?.sessionNonce &&
                    session?.unreadableCompatibility(envelope.exchangeId) == true) {
                    armConfigurationTimeout()
                    pumpAutomaticConfiguration()
                }
                return
            }
        }
        // Only canonical OTDR pages share this kind with the bench authority response.
        if (benchTextPins != null && configurationInfo?.minorVersion == CompanionAuthorityCodec.PROFILE &&
            value.size > 6 && (value[6].toInt() and 255) == CompanionAuthorityCodec.RESPONSE_KIND &&
            configurationFrame?.kind != CompanionDeviceParameterPages.RESPONSE) {
            acceptBenchPacketAuthority(companion, value)
            return
        }
        if (pendingBenchAuthority != null) return
        if (packetV1Enabled && configurationInfo?.minorVersion == 6 && value.size > 6 &&
            (value[6].toInt() and 255) in listOf(CompanionTextCarrierCodec.RESULT, CompanionTextCarrierCodec.RECEIVED, CompanionTextCarrierCodec.DELIVERY)) {
            acceptTextRecord(value); return
        }
        if(configurationInfo?.minorVersion==6 && value.size>6 && (value[6].toInt() and 255)==0x83) {
            acceptPacketEvent(value)
            return
        }
        if(configurationInfo?.minorVersion==6 && state is BleRuntimeState.Ready && !currentPacketAuthority()) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=packetOrigin?.handedOff==true)
            return
        }
        if (configurationFrame?.kind == CompanionDeviceParameterPages.RESPONSE) {
            acceptDeviceParameterPage(configurationFrame)
            return
        }
        if (configurationFrame?.kind == CompanionConfirmationCodec.RESPONSE) {
            if (groupConfirmationSession?.receive(configurationFrame) == true) {
                armGroupConfirmationTimeout()
                pumpAutomaticConfiguration()
            }
            return
        }
        if(configurationFrame?.kind in listOf(0x86,0x87,0x88,CompanionPublicProfileCodec.RESPONSE,
                CompanionGroupConfigurationCodec.RESPONSE_KIND, CompanionLocationCodec.RESPONSE_KIND,
                CompanionDirectConfigurationCodec.RESPONSE_KIND, CompanionCompatibilityCodec.RESPONSE_KIND)) {
            val frame = checkNotNull(configurationFrame)
            if(configurationSession?.receive(frame) == true) {
                armConfigurationTimeout()
                // I-331: a group text waiting behind any other answer goes as soon as that answer is in.
                if (frame.kind == CompanionGroupConfigurationCodec.RESPONSE_KIND ||
                    frame.kind == CompanionLocationCodec.RESPONSE_KIND ||
                    frame.kind == CompanionDirectConfigurationCodec.RESPONSE_KIND ||
                    // D-352: the version check's answer lets the waiting commands go.
                    frame.kind == CompanionCompatibilityCodec.RESPONSE_KIND ||
                    configurationSession?.groupSendWaiting == true ||
                    configurationSession?.groupActionWaiting == true) pumpAutomaticConfiguration()
                return
            }
            // Unsolicited or stale operation results cannot mutate current work.
            return
        }
        val fragment = if(configurationInfo != null) configurationFrame?.let { frame ->
            CompanionFrameKind.fromWire(frame.kind)?.let { CompanionFragment(it,frame.sessionNonce.toLong(),frame.exchangeId.toLong(),payload=frame.payload) }
        } else CompanionProtocolCodec.decodeFragment(value).value
        if (authorizationClaim != null && isPhase(BleNegotiationPhase.AUTHORIZATION_CLAIM)) {
            acceptAuthorizationStreamValue(companion, fragment)
            return
        }
        val expectedPairingSnapshot = fragment != null &&
            fragment.kind == CompanionFrameKind.SNAPSHOT && pairingResultEnabled &&
            pendingStatusRefresh?.let { it.pairing && it.exchangeId == fragment.exchangeId } == true &&
            fragment.sessionNonce == activeSessionNonce && state is BleRuntimeState.Ready
        val isPairingSnapshot = fragment?.kind == CompanionFrameKind.SNAPSHOT &&
            CompanionSemanticCodec.decodePairingStatusSnapshot(fragment.payload).isSuccess
        if (isPairingSnapshot && !expectedPairingSnapshot) return
        val validSemantic = if (expectedPairingSnapshot) {
            CompanionSemanticCodec.decodePairingStatusSnapshot(checkNotNull(fragment).payload).value != null
        } else fragment != null &&
            CompanionSemanticCodec.validateSemanticFragment(fragment) == CompanionSemanticCodecError.NONE
        if (
            fragment == null ||
            fragment.payload.size > (protocolInfo?.maxFragmentPayloadBytes ?: 0) ||
            !validSemantic
        ) {
            if (state is BleRuntimeState.FactoryResetRequesting) {
                factoryResetNotVerified(
                    companion,
                    FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                    canRetryVerification = true,
                )
                return
            }
            failAndRelease(
                if (isPhase(BleNegotiationPhase.INITIAL_SNAPSHOT)) {
                    BleRuntimeFailure.INITIAL_SNAPSHOT_FAILED
                } else BleRuntimeFailure.PROTOCOL_VIOLATION,
            )
            return
        }
        if (isPhase(BleNegotiationPhase.INITIAL_SNAPSHOT)) {
            acceptInitialSnapshot(companion, fragment)
            return
        }
        // Selected-profile status replies are solicited. A late reply cannot interfere with
        // an action that acquired the command lane after the status exchange ended.
        if (configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE &&
            fragment.kind == CompanionFrameKind.SNAPSHOT
        ) {
            val ready = state as? BleRuntimeState.Ready ?: return
            if (fragment.sessionNonce == activeSessionNonce) acceptStatusRefresh(ready, fragment)
            return
        }
        val activeSession = when (val current = state) {
            is BleRuntimeState.Ready -> current.session
            is BleRuntimeState.FactoryResetRequesting -> current.session
            else -> null
        }
        if (activeSession == null || fragment.sessionNonce != activeSessionNonce) {
            if (state is BleRuntimeState.FactoryResetRequesting) {
                factoryResetNotVerified(
                    companion,
                    FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                    canRetryVerification = true,
                )
                return
            }
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        when (fragment.kind) {
            CompanionFrameKind.SNAPSHOT -> {
                val ready = state as? BleRuntimeState.Ready
                if (ready == null) {
                    factoryResetNotVerified(
                        companion,
                        FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                        canRetryVerification = true,
                    )
                } else {
                    acceptSnapshotUpdate(ready, fragment)
                }
            }
            CompanionFrameKind.ACTION_RESULT -> acceptActionResult(activeSession, fragment)
            else -> {
                if (state is BleRuntimeState.FactoryResetRequesting) {
                    factoryResetNotVerified(
                        companion,
                        FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                        canRetryVerification = true,
                    )
                } else {
                    failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
                }
            }
        }
    }

    private fun acceptAuthorizationStreamValue(companion: BleDiscoveredCompanion, fragment: CompanionFragment?) {
        val claim = authorizationClaim
        val info = authorizationProtocolInfo
        if (claim == null || info == null || fragment == null || fragment.payload.size > info.maxFragmentPayloadBytes) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        val observation = authorizationTracker.observe(generation.toULong(), fragment)
        if (!observation.accepted) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        when (observation.phase) {
            CompanionAuthorizationResponsePhase.PENDING -> emitAuthorizationEvent(
                claim,
                DeviceAuthorizationClaimEvent.Pending(claim.publicOperationToken),
            ).also {
                claim.pendingReported = true
                if (
                    authorizationClaim?.operationId == claim.operationId &&
                    isPhase(BleNegotiationPhase.AUTHORIZATION_CLAIM)
                ) {
                    armNegotiationTimeout(
                        generation,
                        BleNegotiationPhase.AUTHORIZATION_CLAIM,
                        AUTHORIZATION_RESULT_TIMEOUT_MILLIS,
                    )
                }
            }
            CompanionAuthorizationResponsePhase.TERMINAL -> {
                when (observation.outcome) {
                    CompanionAuthorizationClaimOutcome.ACCEPTED -> {
                        operationTimeoutLease?.close()
                        operationTimeoutLease = null
                        claim.terminal = true
                        claim.promoted = true
                        emitAuthorizationEvent(
                            claim,
                            DeviceAuthorizationClaimEvent.Accepted(claim.publicOperationToken),
                        )
                        continueAfterAuthorizationPromotion(companion, claim)
                    }
                    CompanionAuthorizationClaimOutcome.REPLACED -> {
                        // The protocol codec retains this legacy value for compatibility, but V1
                        // exposes no replacement claim. It can never promote app authority.
                        failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
                    }
                    CompanionAuthorizationClaimOutcome.DENIED -> {
                        operationTimeoutLease?.close()
                        operationTimeoutLease = null
                        // The board refused this phone: that needs the person, never an automatic retry.
                        if (claim.automaticReturningOwner) savedBoardRetryStopped = true
                        claim.terminal = true
                        emitAuthorizationEvent(claim, DeviceAuthorizationClaimEvent.Denied(claim.publicOperationToken))
                        if (authorizationClaim?.operationId == claim.operationId) authorizationEnded()
                    }
                }
            }
            else -> failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        }
    }

    private fun emitAuthorizationEvent(claim: RuntimeAuthorizationClaim, event: DeviceAuthorizationClaimEvent) {
        if (authorizationClaim?.operationId != claim.operationId) return
        if (deliveringAuthorizationObserver) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        deliveringAuthorizationObserver = true
        try {
            claim.observer(event)
        } catch (_: Exception) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        } finally {
            deliveringAuthorizationObserver = false
        }
    }

    private fun continueAfterAuthorizationPromotion(
        companion: BleDiscoveredCompanion,
        claim: RuntimeAuthorizationClaim,
    ) {
        val info = authorizationProtocolInfo
        if (
            authorizationClaim?.operationId != claim.operationId || !claim.promoted || info == null ||
            !authorizationTracker.allowsNormalCompanionTraffic(generation.toULong()) || gattLease == null
        ) return
        if(!normalProfileConfirmedAfterPromotion) {
            publish(BleRuntimeState.Negotiating(companion,BleNegotiationPhase.PROTOCOL_INFO))
            if(gattLease?.readProtocolInfo()!=true) failAndRelease(BleRuntimeFailure.PROTOCOL_INFO_FAILED)
            else if(isPhase(BleNegotiationPhase.PROTOCOL_INFO)) armNegotiationTimeout(generation,BleNegotiationPhase.PROTOCOL_INFO)
            return
        }
        activeSessionNonce = info.provisionalSessionNonce
        val packetProfile=configurationInfo?.minorVersion==6
        if (packetProfile && !currentPacketAuthority(bind = true, preReady = companion)) {
            if (benchTextPins != null && benchAuthority == null) beginBenchPacketAuthority(companion)
            else failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED)
            return
        }
        val exchangeId = if (packetProfile && packetBinding?.wireBinding != null) nextRequestId else firstRequestId
        if (exchangeId !in 1..0xffff_fffeL) {
            failAndRelease(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED)
            return
        }
        val payload = CompanionSemanticCodec.encodeSnapshotRequest()
        val encoded = encodeNormalFragment(
            CompanionFragment(
                kind = CompanionFrameKind.SNAPSHOT_REQUEST,
                sessionNonce = activeSessionNonce,
                exchangeId = exchangeId,
                payload = payload,
            ),
        ) ?: return failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        pendingSnapshotExchangeId = exchangeId
        publish(BleRuntimeState.Negotiating(companion, BleNegotiationPhase.INITIAL_SNAPSHOT))
        if (!hasActiveGattPhase(BleNegotiationPhase.INITIAL_SNAPSHOT)) return
        if(packetProfile && !currentPacketAuthority(preReady=companion)) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=false);return
        }
        val written=if(packetProfile) try { gattLease?.writeCommandWithResponse(encoded)==true } catch(_:Exception) { false } else gattLease?.writeCommandWithResponse(encoded)==true
        if(packetProfile && (!written || !currentPacketAuthority(preReady=companion))) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=false);return
        }
        if (!written) {
            failAndRelease(BleRuntimeFailure.INITIAL_SNAPSHOT_FAILED)
        } else if (isPhase(BleNegotiationPhase.INITIAL_SNAPSHOT)) {
            armNegotiationTimeout(generation, BleNegotiationPhase.INITIAL_SNAPSHOT)
        }
    }

    private fun acceptInitialSnapshot(companion: BleDiscoveredCompanion, fragment: CompanionFragment) {
        val packetProfile=configurationInfo?.minorVersion==6
        if(packetProfile && !currentPacketAuthority(preReady=companion)) {
            failAndRelease(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED);return
        }
        val info = protocolInfo
        val snapshot = if (fragment.kind == CompanionFrameKind.SNAPSHOT) {
            CompanionSemanticCodec.decodeStatusSnapshot(fragment.payload).value
        } else null
        if (
            info == null || snapshot == null ||
            (
                pendingSnapshotExchangeId != 0L &&
                    (fragment.exchangeId != pendingSnapshotExchangeId || fragment.sessionNonce != activeSessionNonce)
                )
        ) {
            failAndRelease(BleRuntimeFailure.INITIAL_SNAPSHOT_FAILED)
            return
        }
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (pendingSnapshotExchangeId == 0L) activeSessionNonce = fragment.sessionNonce
        lastDeviceEventId = fragment.exchangeId
        nextRequestId = maxOf(nextRequestId, if (pendingSnapshotExchangeId == 0L) {
            firstRequestId
        } else {
            pendingSnapshotExchangeId + 1
        })
        pendingAction = null
        pendingSnapshotExchangeId = 0
        authorizationClaim = null
        reconnectAttempt = 0
        periodicReconnect = false
        savedBoardSeen = true
        // I-604: from here on this is the phone's own device, also right after the first pairing. An Add Device scan
        // never lists it, and only this route is tried again by itself.
        retryDiscoveryRoute = DiscoveryRoute.RETURNING_OWNER
        runCatching { stayDisconnected.saveFromDevice(false) }
        runCatching { stayDisconnected.saveStoppedSearch(false) }
        savedBoardRetryStopped = false
        savedBoardRetryStep = 0
        val groupLocation = GroupLocationSnapshot.authoritativeUnavailable(
            snapshot.revision,
            snapshot.positionSharing,
        ) ?: return failAndRelease(BleRuntimeFailure.INITIAL_SNAPSHOT_FAILED)
        facade.authenticatedSessionReady()
        if(packetProfile && !currentPacketAuthority(preReady=companion)) {
            retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=false);return
        }
        publish(
            BleRuntimeState.Ready(
                BleActiveSession(
                    companion, fragment.sessionNonce, snapshot, info, groupLocation,
                    statusReadAtMillis = if (configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE)
                        confirmationClockMillis().takeIf { it >= 0 } else null,
                    boardPairing = BoardPairingState.Available.takeIf {
                        normalProfileConfirmedAfterPromotion &&
                            configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE
                    },
                ),
            ),
        )
        initializeConfigurationSession()
        pairingResultEnabled = normalProfileConfirmedAfterPromotion &&
            configurationInfo?.minorVersion == CompanionPublicProfileCodec.PROFILE &&
            gattLease?.pairingResultSupported == true
        if (statusRefreshTimer == null) {
            scheduleStatusRefresh(if (pairingResultEnabled || canPollPacketParameters() || diagnosticsActive) 0
                else STATUS_REFRESH_INTERVAL_MILLIS)
        }
    }

    private fun acceptSnapshotUpdate(ready: BleRuntimeState.Ready, fragment: CompanionFragment) {
        if (fragment.exchangeId <= lastDeviceEventId) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        val snapshot = CompanionSemanticCodec.decodeStatusSnapshot(fragment.payload).value
        if (snapshot == null || snapshot.revision < ready.session.snapshot.revision) {
            failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            return
        }
        lastDeviceEventId = fragment.exchangeId
        val groupLocation = ready.session.groupLocation.withAuthoritativeStatus(
            snapshot.revision,
            snapshot.positionSharing,
        ) ?: return failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
        publish(BleRuntimeState.Ready(ready.session.copy(snapshot = snapshot, groupLocation = groupLocation)))
    }

    private fun acceptStatusRefresh(ready: BleRuntimeState.Ready, fragment: CompanionFragment) {
        val pending = pendingStatusRefresh ?: return
        if (pending.parameters != null || fragment.exchangeId != pending.exchangeId) return
        val now = confirmationClockMillis()
        if (now < pending.startedAtMillis || now - pending.startedAtMillis >= ACTION_RESULT_TIMEOUT_MILLIS) return
        val previous = ready.session.snapshot
        val pairingSnapshot = if (pending.pairing) {
            CompanionSemanticCodec.decodePairingStatusSnapshot(fragment.payload).value ?: return
        } else null
        val snapshot = pairingSnapshot?.snapshot ?:
            CompanionSemanticCodec.decodeStatusSnapshot(fragment.payload).value ?: return
        if (snapshot.revision < previous.revision ||
            (snapshot.revision == previous.revision && snapshot != previous)) return
        val groupLocation = ready.session.groupLocation.withAuthoritativeStatus(
            snapshot.revision, snapshot.positionSharing,
        ) ?: return
        val pairingState = if (pairingSnapshot != null) {
            acceptPairingProjection(ready.session.boardPairing, pairingSnapshot.pairing) ?: return
        } else ready.session.boardPairing
        publish(BleRuntimeState.Ready(ready.session.copy(
            snapshot = snapshot, groupLocation = groupLocation, statusReadAtMillis = now,
            boardPairing = pairingState,
        )))
        if (pendingStatusRefresh !== pending) return
        val lastAttempt = lastParameterRequestAtMillis
        if (canRefreshStatus() && gattLease?.deviceParametersSupported == true &&
            (lastAttempt == null || now - lastAttempt >= parameterRefreshInterval())
        ) {
            lastParameterRequestAtMillis = now
            requestParameterPage(ParameterRead(), now, now)
        } else {
            finishStatusRefresh()
        }
    }

    private fun acceptPairingProjection(
        current: BoardPairingState?, result: CompanionPairingResult,
    ): BoardPairingState? {
        if (current == null) return null
        val previous = lastPairingResult
        if (previous != null && (result.revision < previous.revision ||
                (result.revision == previous.revision && result != previous))) return null
        val origin = pairingOrigin
        if (result.state == CompanionPairingState.NONE) {
            lastPairingResult = result
            return if (origin != null && current is BoardPairingState.Ready) current
                else BoardPairingState.Available
        }
        if (origin != null && (result.originExchangeId != origin.exchangeId ||
                result.originSessionNonce != origin.sessionNonce)) return null
        lastPairingResult = result
        if (result.state == CompanionPairingState.RUNNING) {
            return if (origin != null && current is BoardPairingState.Ready) current
                else BoardPairingState.Unknown
        }
        return BoardPairingState.Result(result, historical = origin == null)
    }

    private fun acceptActionResult(session: BleActiveSession, fragment: CompanionFragment) {
        if(configurationInfo?.minorVersion==6) {
            val origin=packetOrigin ?: return
            val result=CompanionSemanticCodec.decodeActionResult(fragment.payload).value ?: return
            if(fragment.exchangeId.toUInt()!=origin.exchange || result.kind!=CompanionActionKind.QUICK_STATUS ||
                result.quickStatus?.wireValue!=origin.detail) return
            if(!currentPacketAuthority()) {
                retirePacket(BleRuntimeFailure.SECURITY_REQUIREMENT_FAILED,unknown=true);return
            }
            if(origin.result!=null) {
                if(origin.result!=result) {
                    packetRadioState=packetRadioState.copy(lastActionResult=result)
                    updatePacketPhase(BlePacketDeliveryPhase.OUTCOME_UNKNOWN)
                    retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION,unknown=true)
                }
                return
            }
            origin.result=result
            packetRadioState=packetRadioState.copy(lastActionResult=result)
            pendingAction=null;operationTimeoutLease?.close();operationTimeoutLease=null
            if(result.disposition==CompanionActionDisposition.REJECTED) {
                origin.terminal=true
                updatePacketPhase(if(origin.observed) BlePacketDeliveryPhase.OUTCOME_UNKNOWN else BlePacketDeliveryPhase.AUTHORITATIVE_REJECTION)
                retirePacket(BleRuntimeFailure.PROTOCOL_VIOLATION,
                    unknown=origin.observed)
                return
            }
            if(packetDelivery.currentRequest?.phase==BlePacketDeliveryPhase.AWAITING_ACCEPTANCE)
                updatePacketPhase(BlePacketDeliveryPhase.QUEUE_ACCEPTED)
            if(!origin.terminal) armPacketTimeout(origin)
            publish(BleRuntimeState.Ready(session.copy(lastActionResult=result)))
            return
        }
        val pending = pendingAction
        val result = CompanionSemanticCodec.decodeActionResult(fragment.payload).value
        if (
            pending == null ||
            fragment.exchangeId != pending.exchangeId ||
            result == null ||
            result.kind != pending.request.kind ||
            result.quickStatus != pending.request.quickStatus ||
            result.criticalAlertId != pending.request.criticalAlertId ||
            result.factoryResetReceipt != pending.request.factoryResetReceipt
        ) {
            if (pending?.request?.kind == CompanionActionKind.FACTORY_RESET) {
                factoryResetNotVerified(
                    session.companion,
                    FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                    canRetryVerification = true,
                )
            } else {
                failAndRelease(BleRuntimeFailure.PROTOCOL_VIOLATION)
            }
            return
        }
        pendingAction = null
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        if (result.kind == CompanionActionKind.FACTORY_RESET) {
            if (result.disposition != CompanionActionDisposition.ADMITTED) {
                factoryResetNotVerified(
                    session.companion,
                    FactoryResetNotVerifiedReason.REQUEST_REJECTED,
                    canRetryVerification = false,
                )
                return
            }
            val target = factoryResetVerificationTarget
            if (target == null || target.receipt != result.factoryResetReceipt) {
                factoryResetNotVerified(
                    session.companion,
                    FactoryResetNotVerifiedReason.MALFORMED_RESPONSE,
                    canRetryVerification = true,
                )
                return
            }
            publish(BleRuntimeState.FactoryResetErasing(session.companion))
            armFactoryResetRestartTimeout(generation, target)
            return
        }
        if (pending.pairingDeadlineMillis != null) {
            val admitted = result.disposition == CompanionActionDisposition.ADMITTED
            val pairing = if (admitted) {
                BoardPairingState.Ready(pending.pairingDeadlineMillis, pending.exchangeId, session.sessionNonce)
            } else BoardPairingState.Rejected(result.rejectReason)
            publish(BleRuntimeState.Ready(session.copy(boardPairing = pairing)))
            if (admitted && pairingResultEnabled) {
                scheduleStatusRefresh(PAIRING_STATUS_REFRESH_INTERVAL_MILLIS)
            }
            return
        }
        publish(BleRuntimeState.Ready(session.copy(lastActionResult = result)))
    }

    private fun handleFactoryResetTransportEnd(companion: BleDiscoveredCompanion): Boolean {
        return when (val current = state) {
            is BleRuntimeState.FactoryResetRequesting -> {
                if (current.session.companion.endpointToken != companion.endpointToken) return false
                factoryResetNotVerified(
                    companion,
                    FactoryResetNotVerifiedReason.CONNECTION_LOST_BEFORE_ACCEPTANCE,
                    canRetryVerification = true,
                )
                true
            }
            is BleRuntimeState.FactoryResetErasing -> {
                if (current.companion.endpointToken != companion.endpointToken) return false
                val target = factoryResetVerificationTarget ?: return false
                beginFactoryResetVerification(target)
                true
            }
            else -> false
        }
    }

    @Synchronized
    fun retryFactoryResetVerification(): Boolean {
        requireOwnerThread()
        if (deliveringObserver || !lifecycleActive || closed) return false
        val current = state as? BleRuntimeState.FactoryResetNotVerified ?: return false
        val target = factoryResetVerificationTarget ?: return false
        if (!current.canRetryVerification) return false
        beginFactoryResetVerification(target)
        return state is BleRuntimeState.FactoryResetVerifying
    }

    private fun beginFactoryResetVerification(target: FactoryResetVerificationTarget) {
        val companion = target.companion ?: RECOVERED_FACTORY_RESET_COMPANION
        if (
            target.receipt == 0uL ||
            factoryResetVerificationTarget?.receipt != target.receipt ||
            facade.loadPendingFactoryResetReceipt() != target.receipt
        ) {
            factoryResetVerificationTarget = null
            invalidateAndRelease()
            publish(
                BleRuntimeState.FactoryResetNotVerified(
                    companion,
                    FactoryResetNotVerifiedReason.VERIFICATION_TIMEOUT,
                    canRetryVerification = false,
                ),
            )
            return
        }
        invalidateAndRelease()
        if (!lifecycleActive || closed || !facade.preflight().isReady) {
            factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_UNAVAILABLE,
                canRetryVerification = true,
            )
            return
        }
        var callbackGeneration = 0L
        val lease = facade.createFactoryResetVerificationScan(target.receipt) { event ->
            onFactoryResetVerificationScanEvent(callbackGeneration, target, event)
        }
        if (lease == null) {
            factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_UNAVAILABLE,
                canRetryVerification = true,
            )
            return
        }
        val nextGeneration = nextGeneration()
        if (nextGeneration == null) {
            lease.close()
            factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_UNAVAILABLE,
                canRetryVerification = true,
            )
            return
        }
        callbackGeneration = nextGeneration
        scanLease = lease
        publish(BleRuntimeState.FactoryResetVerifying(companion))
        if (
            !accepts(callbackGeneration) ||
            scanLease !== lease ||
            state !is BleRuntimeState.FactoryResetVerifying
        ) return
        if (!lease.start()) {
            lease.close()
            if (scanLease === lease) scanLease = null
            factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_UNAVAILABLE,
                canRetryVerification = true,
            )
        }
    }

    @Synchronized
    private fun onFactoryResetVerificationScanEvent(
        callbackGeneration: Long,
        target: FactoryResetVerificationTarget,
        event: BleScanEvent,
    ) {
        requireOwnerThread()
        if (deliveringObserver || !accepts(callbackGeneration)) return
        val companion = target.companion ?: RECOVERED_FACTORY_RESET_COMPANION
        if (state !is BleRuntimeState.FactoryResetVerifying) return
        if (factoryResetVerificationTarget?.receipt != target.receipt) return
        when (event) {
            is BleScanEvent.FactoryResetReceiptObserved -> {
                if (event.receipt != target.receipt) {
                    factoryResetNotVerified(
                        companion,
                        FactoryResetNotVerifiedReason.WRONG_DEVICE_OBSERVED,
                        canRetryVerification = true,
                    )
                    return
                }
                scanLease?.close()
                scanLease = null
                val cleanup = facade.completeFactoryResetVerification(target.receipt)
                when (cleanup) {
                    FactoryResetLocalCleanupResult.FAILED -> factoryResetNotVerified(
                        companion,
                        FactoryResetNotVerifiedReason.LOCAL_RECORD_CLEAR_FAILED,
                        canRetryVerification = true,
                    )
                    FactoryResetLocalCleanupResult.CLEARED,
                    FactoryResetLocalCleanupResult.SYSTEM_BOND_REMAINS,
                    -> {
                        val systemBondRemovalRequired =
                            cleanup == FactoryResetLocalCleanupResult.SYSTEM_BOND_REMAINS
                        factoryResetVerificationTarget = null
                        selected = null
                        invalidateAndRelease()
                        publish(BleRuntimeState.FactoryResetComplete(systemBondRemovalRequired))
                    }
                }
            }
            is BleScanEvent.Candidate -> Unit
            BleScanEvent.Complete -> factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_TIMEOUT,
                canRetryVerification = true,
            )
            is BleScanEvent.Failed -> factoryResetNotVerified(
                companion,
                FactoryResetNotVerifiedReason.VERIFICATION_UNAVAILABLE,
                canRetryVerification = true,
            )
        }
    }

    private fun factoryResetNotVerified(
        companion: BleDiscoveredCompanion,
        reason: FactoryResetNotVerifiedReason,
        canRetryVerification: Boolean,
    ) {
        invalidateAndRelease()
        if (!canRetryVerification) {
            factoryResetVerificationTarget?.let { facade.clearPendingFactoryResetReceipt(it.receipt) }
            factoryResetVerificationTarget = null
        }
        publish(BleRuntimeState.FactoryResetNotVerified(companion, reason, canRetryVerification))
    }

    private fun handleConnectionFailure(
        companion: BleDiscoveredCompanion,
        reason: BleRuntimeFailure,
        transient: Boolean,
        connectionDiagnostic: BleConnectionDiagnostic? = null,
    ) {
        val activeClaim = authorizationClaim
        if (
            activeClaim != null &&
            (!activeClaim.automaticReturningOwner || activeClaim.pendingReported || activeClaim.terminal)
        ) {
            finishAuthorizationTransportFailure(reason, connectionDiagnostic)
            return
        }
        if (activeClaim?.automaticReturningOwner == true) authorizationClaim = null
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        gattLease?.close()
        gattLease = null
        clearSessionState()
        if (!transient || !lifecycleActive || selected?.endpointToken != companion.endpointToken) {
            selected = null
            publish(BleRuntimeState.Failed(reason, connectionDiagnostic))
            return
        }
        if (maximumReconnectAttempts == 0) {
            selected = null
            publish(
                BleRuntimeState.Failed(
                    BleRuntimeFailure.RECONNECT_EXHAUSTED,
                    connectionDiagnostic,
                ),
            )
            return
        }
        // Saturate the fast-attempt counter; an extended absence cannot wrap it.
        periodicReconnect = reconnectAttempt >= maximumReconnectAttempts
        if (!periodicReconnect) reconnectAttempt += 1
        val attempt = reconnectAttempt
        val scheduleGeneration = nextGeneration() ?: return
        publish(
            BleRuntimeState.Reconnecting(
                companion,
                attempt,
                maximumReconnectAttempts,
                connectionDiagnostic,
                periodic = periodicReconnect,
            ),
        )
        if (
            !accepts(scheduleGeneration) ||
            selected?.endpointToken != companion.endpointToken ||
            state !is BleRuntimeState.Reconnecting
        ) return
        val delay = if (periodicReconnect) PERIODIC_RECONNECT_DELAY_MILLIS else reconnectDelayMillis(attempt)
        reconnectLease = scheduler.schedule(delay) {
            onReconnectTimer(scheduleGeneration, companion, attempt)
        }
    }

    @Synchronized
    private fun onReconnectTimer(
        scheduleGeneration: Long,
        companion: BleDiscoveredCompanion,
        attempt: Int,
    ) {
        requireOwnerThread()
        if (deliveringObserver) return
        if (
            !accepts(scheduleGeneration) ||
            !lifecycleActive ||
            reconnectAttempt != attempt ||
            selected?.endpointToken != companion.endpointToken
        ) return
        reconnectLease = null
        if (periodicReconnect) {
            beginPeriodicDiscovery()
        } else {
            beginReturningOwnerConnection(companion, isReconnect = true)
        }
    }

    private fun reconnectDelayMillis(attempt: Int): Long = 1_000L shl (attempt - 1).coerceAtMost(3)

    private fun beginPeriodicDiscovery() {
        val preflight = facade.preflight()
        if (!preflight.isReady) {
            selected = null
            publish(BleRuntimeState.Blocked(preflight.blocker!!))
        } else if (!beginReturningOwnerDiscovery(periodicCycle = true)) {
            selected = null
            publish(BleRuntimeState.Failed(BleRuntimeFailure.SCAN_START_FAILED))
        }
    }

    private fun armNegotiationTimeout(
        callbackGeneration: Long,
        expectedPhase: BleNegotiationPhase?,
        delayMillis: Long = NEGOTIATION_STEP_TIMEOUT_MILLIS,
    ) {
        operationTimeoutLease?.close()
        operationTimeoutLease = scheduler.schedule(delayMillis) {
            onNegotiationTimeout(callbackGeneration, expectedPhase)
        }
    }

    @Synchronized
    private fun onNegotiationTimeout(callbackGeneration: Long, expectedPhase: BleNegotiationPhase?) {
        requireOwnerThread()
        if (deliveringObserver) return
        if (!accepts(callbackGeneration)) return
        val stillWaiting = if (expectedPhase == null) {
            state is BleRuntimeState.Connecting || state is BleRuntimeState.Reconnecting
        } else {
            isPhase(expectedPhase)
        }
        if (stillWaiting) {
            val reconnecting = state as? BleRuntimeState.Reconnecting
            if (expectedPhase == null && reconnecting != null) {
                handleConnectionFailure(
                    reconnecting.companion,
                    BleRuntimeFailure.NEGOTIATION_TIMEOUT,
                    transient = true,
                )
            } else {
                failAndRelease(BleRuntimeFailure.NEGOTIATION_TIMEOUT)
            }
        }
    }

    private fun armActionTimeout(callbackGeneration: Long, exchangeId: Long) {
        operationTimeoutLease?.close()
        operationTimeoutLease = scheduler.schedule(ACTION_RESULT_TIMEOUT_MILLIS) {
            onActionTimeout(callbackGeneration, exchangeId)
        }
    }

    @Synchronized
    private fun onActionTimeout(callbackGeneration: Long, exchangeId: Long) {
        requireOwnerThread()
        if (deliveringObserver) return
        if (accepts(callbackGeneration) && pendingAction?.exchangeId == exchangeId) {
            val pending = pendingAction
            val companion = when (val current = state) {
                is BleRuntimeState.Ready -> current.session.companion
                is BleRuntimeState.FactoryResetRequesting -> current.session.companion
                else -> null
            }
            if (pending?.request?.kind == CompanionActionKind.FACTORY_RESET && companion != null) {
                factoryResetNotVerified(
                    companion,
                    FactoryResetNotVerifiedReason.RESPONSE_TIMEOUT,
                    canRetryVerification = true,
                )
                return
            }
            if (companion == null) {
                failAndRelease(BleRuntimeFailure.ACTION_RESULT_TIMEOUT)
            } else {
                handleConnectionFailure(companion, BleRuntimeFailure.ACTION_RESULT_TIMEOUT, transient = true)
            }
        }
    }

    private fun armFactoryResetRestartTimeout(
        callbackGeneration: Long,
        target: FactoryResetVerificationTarget,
    ) {
        operationTimeoutLease?.close()
        operationTimeoutLease = scheduler.schedule(FACTORY_RESET_RESTART_TIMEOUT_MILLIS) {
            onFactoryResetRestartTimeout(callbackGeneration, target)
        }
    }

    @Synchronized
    private fun onFactoryResetRestartTimeout(
        callbackGeneration: Long,
        target: FactoryResetVerificationTarget,
    ) {
        requireOwnerThread()
        if (
            deliveringObserver ||
            !accepts(callbackGeneration) ||
            factoryResetVerificationTarget?.receipt != target.receipt ||
            state !is BleRuntimeState.FactoryResetErasing
        ) return
        beginFactoryResetVerification(target)
    }

    private fun isPhase(phase: BleNegotiationPhase): Boolean =
        (state as? BleRuntimeState.Negotiating)?.phase == phase

    private fun hasActiveGattPhase(phase: BleNegotiationPhase): Boolean =
        !closed && lifecycleActive && gattLease != null && isPhase(phase)

    private fun failAndRelease(reason: BleRuntimeFailure) {
        if (authorizationClaim != null) {
            finishAuthorizationTransportFailure(reason)
            return
        }
        selected = null
        invalidateAndRelease()
        authorizationClaim = null
        publish(BleRuntimeState.Failed(reason))
    }

    private fun finishAuthorizationTransportFailure(
        reason: BleRuntimeFailure,
        connectionDiagnostic: BleConnectionDiagnostic? = null,
    ) {
        val claim = authorizationClaim ?: return
        if (claim.terminal) {
            selected = null
            invalidateAndRelease()
            authorizationClaim = null
            publish(BleRuntimeState.Failed(reason, connectionDiagnostic))
            return
        }
        val event = when {
            claim.pendingReported -> DeviceAuthorizationClaimEvent.AuthorityUnknown(claim.publicOperationToken)
            reason == BleRuntimeFailure.AUTHORIZATION_UNSUPPORTED ->
                DeviceAuthorizationClaimEvent.Unsupported(claim.publicOperationToken)
            else -> DeviceAuthorizationClaimEvent.Unavailable(claim.publicOperationToken)
        }
        claim.terminal = true
        selected = null
        invalidateAndRelease()
        authorizationClaim = null
        publish(BleRuntimeState.Failed(reason, connectionDiagnostic))
        emitDetachedAuthorizationEvent(claim, event)
    }

    private fun emitDetachedAuthorizationEvent(
        claim: RuntimeAuthorizationClaim,
        event: DeviceAuthorizationClaimEvent,
    ) {
        if (deliveringAuthorizationObserver) return
        deliveringAuthorizationObserver = true
        try {
            claim.observer(event)
        } catch (_: Exception) {
            // Transport authority is already released; presentation failure cannot reacquire it.
        } finally {
            deliveringAuthorizationObserver = false
        }
    }

    private fun nextGeneration(): Long? {
        if (generation == Long.MAX_VALUE) {
            if (authorizationClaim != null) {
                finishAuthorizationTransportFailure(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED)
                return null
            }
            selected = null
            invalidateAndRelease(incrementGeneration = false)
            publish(BleRuntimeState.Failed(BleRuntimeFailure.SESSION_COUNTER_EXHAUSTED))
            return null
        }
        generation += 1
        return generation
    }

    private fun accepts(callbackGeneration: Long): Boolean =
        !closed && lifecycleActive && callbackGeneration == generation

    private fun invalidateAndRelease(incrementGeneration: Boolean = true) {
        closeAuthorizationTransport()
        if (incrementGeneration && generation < Long.MAX_VALUE) generation += 1
        reconnectLease?.close()
        reconnectLease = null
        operationTimeoutLease?.close()
        operationTimeoutLease = null
        scanLease?.close()
        scanLease = null
        gattLease?.close()
        gattLease = null
        clearSessionState()
    }

    private fun clearSessionState() {
        pendingBenchAuthority = null
        benchAuthority?.invalidate(BlePacketAuthorityAdapter.Invalidation.DISCONNECT)
        benchAuthority = null
        textConversation.retire(textHandedOff); textHandedOff = false
        finishTextOutboxAttempt()
        outboxBinding = null
        outboxTimer?.close()
        outboxTimer = null
        textTimeout?.close(); textTimeout = null; textExpiry?.close(); textExpiry = null
        packetEventCursor = 0u; textOperation = 0uL
        val origin=packetOrigin
        if(origin!=null && !origin.terminal) updatePacketPhase(
            if(origin.handedOff) BlePacketDeliveryPhase.OUTCOME_UNKNOWN else BlePacketDeliveryPhase.NOT_SENT)
        packetDelivery=packetDelivery.copy(available=false,
            currentRequest=packetDelivery.currentRequest?.copy(currentAttachment=false),
            receivedStatus=packetDelivery.receivedStatus?.copy(currentAttachment=false))
        if(packetOrigin?.handedOff==true && packetOrigin?.terminal!=true)
            packetRadioState=packetRadioState.copy(outcomeUnknown=true)
        packetTimeout?.close();packetTimeout=null
        quickStatusRecipient=null
        packetBinding=null;packetReceiver.disconnect();packetOrigin=null
        groupConfirmationSession?.endSession()
        groupConfirmationSession = null
        groupConfirmationTimeout?.close()
        groupConfirmationTimeout = null
        matchedSetupLabel = null
        displayTimeChanges?.close()
        displayTimeChanges=null
        automaticNameReadPending=false
        automaticTimeSyncPending=false
        automaticGroupReadPending=false
        automaticCompatibilityPending=false
        groupChatDue=false
        groupLocationDue=false
        groupCheckDue=false
        groupJoinTicks=0
        groupChatTimer?.close()
        groupChatTimer=null
        directChatDue=false
        directChatTimer?.close()
        directChatTimer=null
        locationTimer?.close()
        locationTimer=null
        locationCommands.clear()
        locationStaysOn.reset()
        rememberedShareTried.clear()
        updatePhoneGps()
        settingsWriteTimeout?.close()
        settingsWriteTimeout = null
        configurationSession?.unsavedWrite?.let { unsavedSetting = settingsDevice to it }
        configurationSession?.close()
        configurationSession = null
        configurationTimeout?.close()
        configurationTimeout = null
        deviceHeard()
        configurationInfo = null
        normalProfileConfirmedAfterPromotion = false
        gattOpenedObserved = false
        negotiatedMtu = 0
        protocolInfo = null
        activeSessionNonce = 0
        lastDeviceEventId = 0
        nextRequestId = firstRequestId
        pendingAction = null
        pendingSnapshotExchangeId = 0
        statusRefreshTimer?.close()
        statusRefreshTimer = null
        pendingStatusRefresh = null
        statusRefreshWaiting = false
        lastParameterRequestAtMillis = null
        pairingResultEnabled = false
        pairingOrigin = null
        lastPairingResult = null
        authorizationProtocolInfo = null
        authorizationSecurityEvidence = null
    }

    private fun closeAuthorizationTransport() {
        val ownedGeneration = authorizationTransportGeneration
        authorizationTransportGeneration = 0
        if (ownedGeneration != 0L) {
            authorizationTracker.closeTransportGeneration(ownedGeneration.toULong())
        }
    }

    private fun publish(next: BleRuntimeState) {
        updateSavedBoardRetry(next)
        val wasReady = state is BleRuntimeState.Ready
        state = next
        // D-358: the strip's signal read starts when the link becomes ready and stops when it is no longer.
        if (!diagnosticsActive && wasReady != (next is BleRuntimeState.Ready)) {
            if (next is BleRuntimeState.Ready) schedulePhoneSignal() else closePhoneSignalTimer()
        }
        deliverState(observer, next)
        scheduleTextOutbox()
    }

    private fun deliverState(callback: ((BleRuntimeState) -> Unit)?, next: BleRuntimeState) {
        if (callback == null || deliveringObserver) return
        deliveringObserver = true
        try {
            callback(next)
        } catch (_: Exception) {
            // Presentation failure cannot interrupt or acquire transport authority.
            if (observer === callback) observer = null
        } finally {
            deliveringObserver = false
            drainDeferredControls()
        }
    }

    private fun deferControl(control: DeferredRuntimeControl) {
        if (closed) return
        if (control == DeferredRuntimeControl.CLOSE || deferredControlActions.size >= 8) {
            deferredControlActions.clear()
            deferredControlActions.addLast(DeferredRuntimeControl.CLOSE)
        } else {
            deferredControlActions.addLast(control)
        }
    }

    private fun drainDeferredControls() {
        if (deliveringObserver || closed || deferredControlActions.isEmpty()) return
        if (deferredControlActions.contains(DeferredRuntimeControl.CLOSE)) {
            deferredControlActions.clear()
            closeNow()
            return
        }
        while (!deliveringObserver && !closed && deferredControlActions.isNotEmpty()) {
            when (deferredControlActions.removeFirst()) {
                DeferredRuntimeControl.START -> startNow()
                DeferredRuntimeControl.STOP -> stopNow()
                DeferredRuntimeControl.DISCONNECT -> disconnectNow()
                DeferredRuntimeControl.CLOSE -> {
                    closeNow()
                    return
                }
            }
        }
    }

    private fun requireOwnerThread() {
        check(threadVerifier.isOwnerThread()) { "BLE runtime access must stay on its owner thread." }
    }
}
