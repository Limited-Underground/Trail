package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionServerDirectCodec
import io.github.nbjelanovic.otprotocol.OtxtPayloadCodec

/**
 * I-395 (2026-12-16 bench): the message box took more text than one message holds (the counter showed 180/86 and
 * Send stayed off). The box now stops at the limit, counted the way the device counts it (UTF-8 bytes). Pasted text
 * is cut at the last whole character that fits.
 */
internal object V1TextLimit {
    const val DIRECT = CompanionDirectConfigurationCodec.SEND_TEXT_BYTES
    const val GROUP = CompanionGroupConfigurationCodec.MAX_GROUP_TEXT_BYTES
    const val SERVER = CompanionServerDirectCodec.MAX_TEXT_BYTES
    const val PAIRED_DEVICE = OtxtPayloadCodec.SEND_TEXT_UTF8_BYTES

    fun cap(text: String, maxBytes: Int): String {
        if (text.encodeToByteArray().size <= maxBytes) return text
        var bytes = 0
        var end = 0
        while (end < text.length) {
            val point = text.codePointAt(end)
            val size = String(Character.toChars(point)).encodeToByteArray().size
            if (bytes + size > maxBytes) break
            bytes += size
            end += Character.charCount(point)
        }
        return text.substring(0, end)
    }
}
