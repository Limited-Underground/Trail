package io.github.nbjelanovic.otclient

import android.os.SystemClock
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.text.KeyboardActions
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
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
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

sealed interface BoardPairingState {
    data object Available : BoardPairingState
    data object Waiting : BoardPairingState
    data object Unknown : BoardPairingState
    data class Result(val result: CompanionPairingResult, val historical: Boolean = false) : BoardPairingState
    /** [exchangeId] and [sessionNonce] name the pairing request, as its result does (originExchangeId, originSessionNonce). */
    data class Ready(val deadlineMillis: Long, val exchangeId: Long = 0, val sessionNonce: Long = 0) : BoardPairingState
    data class Rejected(val reason: CompanionActionRejectReason) : BoardPairingState

    fun isBusy(nowMillis: Long): Boolean =
        this == Waiting || (this is Ready && nowMillis < deadlineMillis)
}

/** I-453: a pairing request kept while another request holds the device's lane. */
internal class BoardPairingSendWait(val request: CompanionActionRequest, val starterCode: String?, val sinceMillis: Long)

internal const val BOARD_PAIRING_SEND_RETRY_MS = 500L
internal const val BOARD_PAIRING_SEND_WAIT_MS = 20_000L

/** I-453: what a pairing request turned away says, by the check that turned it away. */
internal fun boardPairingSendRefusal(guard: V1ActionGuard?): String = when (guard) {
    V1ActionGuard.TEXT_SENDING -> "Couldn't send the pairing request: your device is still trying to send a message " +
        "to the paired device. Try again in a minute."
    V1ActionGuard.PAIRING_UNDER_WAY -> "A pairing is already under way on your device. Wait for it to end, then try again."
    V1ActionGuard.NOT_CONNECTED -> "Couldn't send the pairing request: your device isn't connected."
    V1ActionGuard.APP_BUSY, V1ActionGuard.ACTION_OUT, V1ActionGuard.STATUS_READ,
    V1ActionGuard.DEVICE_SETTINGS_BUSY, V1ActionGuard.GROUP_BUSY ->
        "Couldn't send the pairing request.\nYour device is busy. Try again in a moment."
    else -> "Couldn't send the pairing request.\nCheck the connection and try again."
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

/** I-267: [result] is the end of the attempt this phone cancelled, after the device took its Reject. */
internal fun boardPairCancelEnded(cancel: V1BoardPairCancel?, result: BoardPairingState.Result): Boolean =
    cancel != null && cancel.rejected && !result.historical &&
        result.result.originExchangeId == cancel.exchangeId && result.result.originSessionNonce == cancel.sessionNonce &&
        (result.result.state == CompanionPairingState.FAILED || result.result.state == CompanionPairingState.CANCELLED)

internal const val V1_BOARD_PAIR_ATTEMPT_TAG = "board-pair-attempt"

/** I-056: why the two phones' countdowns differ, and which one counts. */
internal const val BOARD_PAIRING_WINDOW_NOTE =
    "The other phone has its own countdown. Pairing has to finish before the first of the two runs out."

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
    /** I-267: the attempt cancelled on this phone, from the runtime (kept while the screen is away). */
    boardPairCancel: V1BoardPairCancel? = null,
    submit: (CompanionActionRequest) -> Boolean,
) {
    // D-219: the step and code survive a rotation in memory only; the one-time code is never put
    // in the saved-state bundle.
    var role by rememberAcrossRotation<CompanionEnrollmentRole?> { null }
    var codeText by rememberAcrossRotation { "" }
    var submittedInitiatorCode by remember { mutableStateOf<String?>(null) }
    var sendFailed by remember { mutableStateOf(false) }
    // I-453: why the last pairing request was turned away, and a request waiting for the device's lane to free.
    var sendRefusal by remember { mutableStateOf<V1ActionGuard?>(null) }
    var waitingSend by remember { mutableStateOf<BoardPairingSendWait?>(null) }
    fun sendTurnedAway(guard: V1ActionGuard?) {
        sendFailed = true
        sendRefusal = guard
        onInitiatorCodeSubmitted?.invoke(null)
    }
    fun sendWent(starterCode: String?) {
        submittedInitiatorCode = starterCode.takeIf { onInitiatorCodeSubmitted == null }
    }
    // I-453 (2026-12-22 bench): a text stuck at "Waiting" kept the device's one lane busy, and a pairing request tapped
    // then was turned away at once. One that finds the lane held now tries again every half second for up to 20 s.
    LaunchedEffect(waitingSend) {
        val wait = waitingSend ?: return@LaunchedEffect
        while (true) {
            delay(BOARD_PAIRING_SEND_RETRY_MS)
            V1ActionRefusals.clear()
            if (submit(wait.request)) {
                waitingSend = null
                sendWent(wait.starterCode)
                return@LaunchedEffect
            }
            val guard = V1ActionRefusals.last
            if (guard?.laneHeld != true || clockMillis() - wait.sinceMillis >= BOARD_PAIRING_SEND_WAIT_MS) {
                waitingSend = null
                sendTurnedAway(guard)
                return@LaunchedEffect
            }
        }
    }
    var resumeRequested by remember(state) { mutableStateOf(false) }
    // I-267: shown at once on tap, before the runtime's state comes back.
    var cancelTapped by remember(state) { mutableStateOf(false) }
    var cancelFailed by remember(state) { mutableStateOf(false) }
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
    // I-327: asked again once the device answered the request (the first ask goes while the request is still out).
    val readyAttempt = (state as? BoardPairingState.Ready)?.takeIf { attemptActive }
    LaunchedEffect(readyAttempt?.exchangeId, readyAttempt?.sessionNonce) {
        if (readyAttempt != null) onDirectAction(V1DirectAction.WatchApprovals(true))
    }
    // I-267: the device has no command to end a pairing attempt before it finds the other device, and it
    // never pairs without this phone's approval. Cancel is kept by the runtime, which answers the device's
    // approval request for this attempt with Reject until the window ends, on screen or not.
    val cancelled = state is BoardPairingState.Ready && attemptActive &&
        (cancelTapped || boardPairCancel?.names(state) == true)
    fun cancelAttempt(ready: BoardPairingState.Ready) {
        val accepted = onDirectAction(V1DirectAction.CancelBoardPair(
            V1BoardPairCancel(ready.exchangeId, ready.sessionNonce, ready.deadlineMillis)))
        cancelTapped = accepted
        cancelFailed = !accepted
        if (accepted) {
            submittedInitiatorCode = null
            onInitiatorCodeSubmitted?.invoke(null)
        }
    }
    // Codes are read between two phones and two device screens (D-221 Q-13).
    V1KeepScreenOnWhile(attemptActive || role != null)
    // I-327: the attempt's card sits low on the Device screen. It is scrolled into view when the attempt starts
    // (Keep the devices close, with Cancel) and again when the Approve card appears, which is also announced and felt.
    val attemptCard = remember { BringIntoViewRequester() }
    val haptics = LocalHapticFeedback.current
    val approvalShown = readyAttempt != null && !cancelled && approval?.let { boardPairApprovalLines(it) } != null
    LaunchedEffect(readyAttempt?.exchangeId, readyAttempt?.sessionNonce, approvalShown) {
        if (readyAttempt == null) return@LaunchedEffect
        if (approvalShown) haptics.performHapticFeedback(HapticFeedbackType.LongPress)
        attemptCard.bringIntoView()
    }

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
                Column(Modifier.fillMaxWidth().bringIntoViewRequester(attemptCard).testTag(V1_BOARD_PAIR_ATTEMPT_TAG),
                    verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    if (cancelled) {
                        Text("Pairing cancelled on this phone.")
                        Text("This phone won't approve the other device, so the devices can't pair. Your device stops trying when it finds the other device or when the pairing window ends.")
                    } else if (approval != null && lines != null) {
                        Text("Approve the other device", style = MaterialTheme.typography.titleMedium,
                            modifier = Modifier.semantics { liveRegion = LiveRegionMode.Assertive })
                        Text(lines.first)
                        Text(lines.second, style = MaterialTheme.typography.titleLarge)
                        Text("The other phone shows the same two IDs the other way round. Approve only if they match.")
                        Button(onClick = { onDirectAction(V1DirectAction.Approve(approval)) }) { Text("Approve") }
                        // Cancel: the runtime answers this request (and any repeat of it) with Reject.
                        OutlinedButton(onClick = { cancelAttempt(state) }) { Text("Cancel") }
                    } else {
                        Text("Keep the devices close.\nThis phone asks you to approve the other device when the devices find each other. Nothing to press on the devices.")
                        // I-267: a way out before the window ends, on both phones.
                        OutlinedButton(onClick = { cancelAttempt(state) }) { Text("Cancel") }
                    }
                    if (cancelFailed) Text("Couldn't cancel on this phone. Don't approve the other device; the pairing window ends by itself.")
                    val seconds = (remaining + 999) / 1000
                    Text("Pairing window: ${seconds / 60}:${(seconds % 60).toString().padStart(2, '0')} left")
                    // I-056: each phone's window starts at its own Send to my device, and the devices don't
                    // tell each other theirs. The window that started first ends first and ends the attempt.
                    if (!cancelled) Text(BOARD_PAIRING_WINDOW_NOTE, style = MaterialTheme.typography.bodySmall)
                }
                return
            }
            if (boardPairCancel?.names(state) == true) Text("Pairing was cancelled.")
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
            // I-267: only the cancelled attempt's own end, after the device took the Reject, says cancelled;
            // any other result keeps its own reason.
            val (title, detail) = if (boardPairCancelEnded(boardPairCancel, state)) "Pairing was cancelled." to null
                else boardPairingResultText(state.result)
            Text(title)
            detail?.let { Text(it) }
            if (state.result.state == CompanionPairingState.INCOMPLETE && !resumeRequested) {
                OutlinedButton(onClick = { resumeRequested = true }) { Text("Resume pairing") }
                return
            }
        }
    }

    if (waitingSend != null) Text("Waiting for your device to finish another request.")
    if (sendFailed) Text(boardPairingSendRefusal(sendRefusal))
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
            val code = pairingCodeNumber(codeText)
            fun sendCode() {
                val submittedCode = codeText
                codeText = ""
                role = null
                val starterCode = submittedCode.takeIf { selectedRole == CompanionEnrollmentRole.INITIATOR }
                onInitiatorCodeSubmitted?.invoke(starterCode)
                sendFailed = false
                sendRefusal = null
                val request = CompanionActionRequest(
                    CompanionActionKind.START_ENROLLMENT, enrollmentRole = selectedRole, pairingCode = checkNotNull(code),
                )
                V1ActionRefusals.clear()
                when {
                    submit(request) -> sendWent(starterCode)
                    V1ActionRefusals.last?.laneHeld == true ->
                        waitingSend = BoardPairingSendWait(request, starterCode, clockMillis())
                    else -> sendTurnedAway(V1ActionRefusals.last)
                }
            }
            if (selectedRole == CompanionEnrollmentRole.INITIATOR) {
                Text(codeText, style = MaterialTheme.typography.displaySmall)
                Text("Tap Join pairing on the other phone and enter this code.\nThen tap Send to my device.")
            } else {
                // I-453 (2026-12-22 bench): on the S24 the keyboard covered Send to my device after the code was typed,
                // so the code never went. The sixth digit closes the keyboard, and its Send key sends the code too.
                val keyboard = LocalSoftwareKeyboardController.current
                OutlinedTextField(
                    value = codeText,
                    onValueChange = { value ->
                        codeText = value.filter { it in '0'..'9' }.take(6)
                        if (codeText.length == 6) keyboard?.hide()
                    },
                    label = { Text("6-digit pairing code") },
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Send),
                    keyboardActions = KeyboardActions(onSend = {
                        if (pairingCodeNumber(codeText) != null) {
                            keyboard?.hide()
                            sendCode()
                        }
                    }),
                    singleLine = true,
                )
            }
            OutlinedButton(onClick = { sendCode() }, enabled = code != null) { Text("Send to my device") }
            TextButton(onClick = {
                codeText = ""
                role = null
            }) { Text("Cancel") }
        }
    }
}
