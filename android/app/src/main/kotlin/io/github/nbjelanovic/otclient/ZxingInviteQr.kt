package io.github.nbjelanovic.otclient

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.ViewModel
import com.google.zxing.BarcodeFormat
import com.google.zxing.EncodeHintType
import com.google.zxing.WriterException
import com.google.zxing.qrcode.QRCodeWriter
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import com.journeyapps.barcodescanner.ScanOptions

/**
 * D-170 (c): group invite QR with open-source ZXing, no Google Play services. Showing uses
 * ZXing core; scanning uses zxing-android-embedded's capture screen, which asks for the
 * camera permission only when the person taps Scan.
 */
internal class ZxingInviteQr(
    private val now: () -> Long = System::currentTimeMillis,
    private val slot: ScannedInviteSlot = ScannedInviteSlot(),
    private val launch: (ScanOptions) -> Unit,
) : V1InviteQr {
    private var pending: ((String?) -> Unit)? = null

    private var held: ScannedInviteSlot.Held?
        get() = slot.held
        set(value) { slot.held = value }

    override val scanning: Boolean get() = pending != null

    override val scanned: String?
        get() = held?.takeIf { now() - it.atMs in 0 until HOLD_MS }?.code

    override fun takeScanned(): String? = scanned.also { held = null }

    override fun matrix(text: String): Array<BooleanArray>? = qrMatrix(text)

    override fun scan(onResult: (String?) -> Unit): Boolean {
        if (pending != null) return false
        held = null
        pending = onResult
        val options = ScanOptions()
            .setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            .setPrompt("Scan the MeshTrail invitation")
            .setBeepEnabled(false)
            .setOrientationLocked(false)
        return try {
            launch(options)
            true
        } catch (_: RuntimeException) {
            pending = null
            false
        }
    }

    /** The capture screen's result; null when cancelled. */
    fun delivered(text: String?) {
        // A result can reach a rebuilt Activity (the phone turned while the scanner was open),
        // whose binding never started the scan: the code is still kept for the Join card.
        if (text != null) held = ScannedInviteSlot.Held(text, now())
        val callback = pending ?: return
        pending = null
        callback(text)
    }

    companion object {
        /** An invitation works for three minutes; a scanned code is not kept longer. */
        const val HOLD_MS = 3 * 60_000L

        /** Module matrix (true = dark), no quiet zone; the screen adds the margin. */
        fun qrMatrix(text: String): Array<BooleanArray>? = try {
            val bits = QRCodeWriter().encode(
                text,
                BarcodeFormat.QR_CODE,
                0,
                0,
                mapOf(EncodeHintType.ERROR_CORRECTION to ErrorCorrectionLevel.M, EncodeHintType.MARGIN to 0),
            )
            Array(bits.height) { y -> BooleanArray(bits.width) { x -> bits.get(x, y) } }
        } catch (_: WriterException) {
            null
        } catch (_: IllegalArgumentException) {
            null
        }
    }
}

/**
 * I-200: where a scanned invitation waits for the Join card. Kept by the Activity's ViewModel
 * store, so it outlives a rebuild of the Activity (turning the phone) but never the Activity
 * closing or the app process (D-219: memory only).
 */
internal class ScannedInviteSlot : ViewModel() {
    class Held(val code: String, val atMs: Long)

    var held by mutableStateOf<Held?>(null)

    override fun onCleared() {
        held = null
    }
}
