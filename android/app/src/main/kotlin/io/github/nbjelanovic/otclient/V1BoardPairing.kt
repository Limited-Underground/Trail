package io.github.nbjelanovic.otclient

import android.os.SystemClock
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.text.input.KeyboardType
import io.github.nbjelanovic.otprotocol.COMPANION_PAIRING_CODE_MAX
import io.github.nbjelanovic.otprotocol.CompanionActionKind
import io.github.nbjelanovic.otprotocol.CompanionActionRejectReason
import io.github.nbjelanovic.otprotocol.CompanionActionRequest
import io.github.nbjelanovic.otprotocol.CompanionApprovalKind
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionEnrollmentRole
import io.github.nbjelanovic.otprotocol.CompanionPairingResult
import io.github.nbjelanovic.otprotocol.CompanionPairingState
import io.github.nbjelanovic.otprotocol.CompanionPairingReason
import io.github.nbjelanovic.otprotocol.MeshTrailDeviceId
import java.security.SecureRandom
import kotlinx.coroutines.delay

// D-110: 5 minutes (was 2, D-087), the same as the board's request window.
internal const val BOARD_PAIRING_WINDOW_MILLIS = 300_000L
private const val CANCEL_REJECT_TRIES = 10
private const val CANCEL_REJECT_RETRY_MILLIS = 1_000L

sealed interface BoardPairingState {
    data object Available : BoardPairingState
    data object Waiting : BoardPairingState
    data object Unknown : BoardPairingState
    data class Result(val result: CompanionPairingResult, val historical: Boolean = false) : BoardPairingState
    data class Ready(val deadlineMillis: Long) : BoardPairingState
    data class Rejected(val reason: CompanionActionRejectReason) : BoardPairingState

    fun isBusy(nowMillis: Long): Boolean =
        this == Waiting || (this is Ready && nowMillis < deadlineMillis)
}

internal fun pairingCodeNumber(text: String): Int? =
    if (text.length == 6 && text.all { it in '0'..'9' }) text.toInt().takeIf { it != 0 } else null

internal fun pairingCodeText(code: Int): String = code.toString().padStart(6, '0')

private fun newPairingCode(): Int = SecureRandom().nextInt(COMPANION_PAIRING_CODE_MAX) + 1

internal fun boardPairingRejection(reason: CompanionActionRejectReason): String = when (reason) {
    CompanionActionRejectReason.UNSUPPORTED_ACTION -> "Your device does not support this way of pairing."
    CompanionActionRejectReason.UNAVAILABLE -> "Your device is unavailable for pairing right now."
    CompanionActionRejectReason.POLICY_DENIED -> "Your device did not allow pairing."
    CompanionActionRejectReason.BUSY -> "Your device already has a pairing request. Wait before trying again."
    else -> "Your device couldn't start pairing. Try again."
}

/**
 * D-271: what the approval card shows. Both phones list both devices' IDs, so the two people can compare them
 * side by side: this phone's "This device" is the other phone's "Other device". Null for a slot of another kind.
 */
internal fun boardPairApprovalLines(slot: CompanionDirectResult.ApprovalSlot): Pair<String, String>? {
    if (slot.kind != CompanionApprovalKind.BOARD_PAIR) return null
    val local = MeshTrailDeviceId.of(slot.local) ?: return null
    val peer = MeshTrailDeviceId.of(slot.peer) ?: return null
    return "This device: $local" to "Other device: $peer"
}

internal fun boardPairingResultText(result: CompanionPairingResult): Pair<String, String?> {
    val peer = result.peerShortId.toString(16).uppercase().padStart(4, '0')
    return when (result.state) {
        CompanionPairingState.PAIRED_LOCAL -> "Paired with device $peer" to
            "Saved on this device. Check the result on the other device."
        CompanionPairingState.PAIRED_BOTH -> "Both devices paired" to "Paired with device $peer"
        CompanionPairingState.INCOMPLETE -> "Pairing incomplete." to
            "Tap Resume pairing on both phones.\nTap Start pairing on the phone that started it before.\nTap Join pairing on the other phone and enter the same new code."
        CompanionPairingState.CANCELLED -> "Pairing was cancelled." to
            "The phone disconnected before pairing finished."
        CompanionPairingState.FAILED -> when (result.reason) {
            CompanionPairingReason.TIMED_OUT -> "Pairing timed out." to
                "Start again and approve the other device on both phones."
            CompanionPairingReason.NO_REPLY -> "The other device didn't answer." to
                "Bring the devices closer and check that both phones used the same pairing code."
            CompanionPairingReason.STORAGE -> "This device couldn't save the pairing." to
                "Check the device screen before trying again."
            CompanionPairingReason.RADIO_UNAVAILABLE -> "This device's radio stopped during pairing." to null
            else -> "Pairing couldn't finish." to "Check the messages on both devices."
        }
        CompanionPairingState.RUNNING -> "Pairing in progress." to
            "Approve the other device on this phone when it asks."
        CompanionPairingState.NONE -> "Pairing result unavailable." to "Check your MeshTrail device screen."
    }
}

@Composable
internal fun V1BoardPairingPanel(
    state: BoardPairingState,
    generateCode: () -> Int = ::newPairingCode,
    clockMillis: () -> Long = SystemClock::elapsedRealtime,
    retainedInitiatorCode: String? = null,
    onInitiatorCodeSubmitted: ((String?) -> Unit)? = null,
    /** D-271: the board's open approval slot and the way to answer it (no button on the device). */
    approval: CompanionDirectResult.ApprovalSlot? = null,
    onDirectAction: (V1DirectAction) -> Boolean = { false },
    submit: (CompanionActionRequest) -> Boolean,
) {
    // D-219: the step and code survive a rotation in memory only; the one-time code is never put
    // in the saved-state bundle.
    var role by rememberAcrossRotation<CompanionEnrollmentRole?> { null }
    var codeText by rememberAcrossRotation { "" }
    var submittedInitiatorCode by remember { mutableStateOf<String?>(null) }
    var sendFailed by remember { mutableStateOf(false) }
    var resumeRequested by remember(state) { mutableStateOf(false) }
    // I-267: the attempt (named by its pairing window) the person cancelled on this phone.
    var cancelledDeadline by rememberAcrossRotation<Long?> { null }
    val deadline = (state as? BoardPairingState.Ready)?.deadlineMillis
    var remaining by remember(deadline) { mutableLongStateOf(deadline?.let { (it - clockMillis()).coerceAtLeast(0) } ?: 0) }
    LaunchedEffect(deadline) {
        if (deadline != null) {
            while (true) {
                remaining = (deadline - clockMillis()).coerceAtLeast(0)
                if (remaining == 0L) break
                delay(minOf(remaining, 1000))
            }
        }
    }

    val attemptActive = state == BoardPairingState.Waiting ||
        (state is BoardPairingState.Ready && remaining > 0)
    LaunchedEffect(attemptActive) {
        if (!attemptActive) submittedInitiatorCode = null
    }
    // D-271: while an attempt runs, the phone reads the board's approval slot.
    DisposableEffect(attemptActive) {
        onDirectAction(V1DirectAction.WatchApprovals(attemptActive))
        onDispose { onDirectAction(V1DirectAction.WatchApprovals(false)) }
    }
    // I-267: the device has no way to stop a pairing attempt before it finds the other device. Once it
    // does, it asks this phone to approve that device: a cancelled attempt answers Cancel (the approval
    // card's Reject), which ends the attempt on the device.
    val cancelled = deadline != null && cancelledDeadline == deadline && attemptActive
    val cancelSlot = approval?.takeIf { cancelled && boardPairApprovalLines(it) != null }
    val latestDirectAction by rememberUpdatedState(onDirectAction)
    fun cancelAttempt(attempt: Long) {
        cancelledDeadline = attempt
        submittedInitiatorCode = null
        onInitiatorCodeSubmitted?.invoke(null)
    }
    LaunchedEffect(cancelSlot) {
        val slot = cancelSlot ?: return@LaunchedEffect
        repeat(CANCEL_REJECT_TRIES) {
            if (latestDirectAction(V1DirectAction.Reject(slot))) return@LaunchedEffect
            delay(CANCEL_REJECT_RETRY_MILLIS)
        }
    }
    // Codes are read between two phones and two device screens (D-221 Q-13).
    V1KeepScreenOnWhile(attemptActive || role != null)

    Text("Pair two devices", style = MaterialTheme.typography.titleMedium)
    val visibleInitiatorCode = if (onInitiatorCodeSubmitted != null) retainedInitiatorCode else submittedInitiatorCode
    if (attemptActive && !cancelled) visibleInitiatorCode?.let { code ->
        Text(code, style = MaterialTheme.typography.displaySmall)
    }
    when (state) {
        BoardPairingState.Available -> Unit
        BoardPairingState.Waiting -> {
            Text("Waiting for your device to answer.")
            return
        }
        is BoardPairingState.Ready -> {
            if (remaining > 0) {
                val lines = approval?.let { boardPairApprovalLines(it) }
                if (cancelled) {
                    Text("Pairing cancelled on this phone.")
                    Text("Your device stops trying when it finds the other device or when the pairing window ends. It doesn't pair.")
                } else if (approval != null && lines != null) {
                    Text("Approve the other device", style = MaterialTheme.typography.titleMedium)
                    Text(lines.first)
                    Text(lines.second, style = MaterialTheme.typography.titleLarge)
                    Text("The other phone shows the same two IDs the other way round. Approve only if they match.")
                    Button(onClick = { onDirectAction(V1DirectAction.Approve(approval)) }) { Text("Approve") }
                    // Cancel answers this slot with Reject (sent once, by the effect above).
                    OutlinedButton(onClick = { cancelAttempt(state.deadlineMillis) }) { Text("Cancel") }
                } else {
                    Text("Keep the devices close.\nThis phone asks you to approve the other device when the devices find each other. Nothing to press on the devices.")
                    // I-267: a way out before the window ends, on both phones.
                    OutlinedButton(onClick = { cancelAttempt(state.deadlineMillis) }) { Text("Cancel") }
                }
                val seconds = (remaining + 999) / 1000
                Text("Pairing window: ${seconds / 60}:${(seconds % 60).toString().padStart(2, '0')} left")
                return
            }
            if (cancelledDeadline == state.deadlineMillis) Text("Pairing was cancelled.")
            else {
                Text("Pairing result unavailable.")
                Text("Check your MeshTrail device screen.")
            }
        }
        is BoardPairingState.Rejected -> if (role == null) Text(boardPairingRejection(state.reason))
        BoardPairingState.Unknown -> {
            Text("Pairing result unavailable.")
            Text("Check your MeshTrail device screen.")
        }
        is BoardPairingState.Result -> {
            if (state.historical) Text("Last pairing attempt")
            // I-267: the attempt cancelled on this phone ends refused on the device; say what the person did.
            val (title, detail) = if (cancelledDeadline != null && !state.historical &&
                (state.result.state == CompanionPairingState.FAILED || state.result.state == CompanionPairingState.CANCELLED)
            ) "Pairing was cancelled." to null else boardPairingResultText(state.result)
            Text(title)
            detail?.let { Text(it) }
            if (state.result.state == CompanionPairingState.INCOMPLETE && !resumeRequested) {
                OutlinedButton(onClick = { resumeRequested = true }) { Text("Resume pairing") }
                return
            }
        }
    }

    if (sendFailed) Text("Couldn't send the pairing request.\nCheck the connection and try again.")
    when (val selectedRole = role) {
        null -> {
            OutlinedButton(onClick = {
                sendFailed = false
                codeText = pairingCodeText(generateCode())
                role = CompanionEnrollmentRole.INITIATOR
            }) { Text("Start pairing") }
            OutlinedButton(onClick = {
                sendFailed = false
                role = CompanionEnrollmentRole.RESPONDER
            }) { Text("Join pairing") }
        }
        else -> {
            if (selectedRole == CompanionEnrollmentRole.INITIATOR) {
                Text(codeText, style = MaterialTheme.typography.displaySmall)
                Text("Tap Join pairing on the other phone and enter this code.\nThen tap Send to my device.")
            } else {
                OutlinedTextField(
                    value = codeText,
                    onValueChange = { value -> codeText = value.filter { it in '0'..'9' }.take(6) },
                    label = { Text("6-digit pairing code") },
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                    singleLine = true,
                )
            }
            val code = pairingCodeNumber(codeText)
            OutlinedButton(onClick = {
                val submittedCode = codeText
                codeText = ""
                role = null
                cancelledDeadline = null
                val starterCode = submittedCode.takeIf { selectedRole == CompanionEnrollmentRole.INITIATOR }
                onInitiatorCodeSubmitted?.invoke(starterCode)
                sendFailed = !submit(CompanionActionRequest(
                    CompanionActionKind.START_ENROLLMENT, enrollmentRole = selectedRole, pairingCode = checkNotNull(code),
                ))
                submittedInitiatorCode = starterCode.takeIf { !sendFailed && onInitiatorCodeSubmitted == null }
                if (sendFailed) onInitiatorCodeSubmitted?.invoke(null)
            }, enabled = code != null) { Text("Send to my device") }
            TextButton(onClick = {
                codeText = ""
                role = null
            }) { Text("Cancel") }
        }
    }
}
