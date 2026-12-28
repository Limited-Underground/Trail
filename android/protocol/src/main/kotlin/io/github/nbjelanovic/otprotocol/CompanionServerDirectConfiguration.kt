package io.github.nbjelanovic.otprotocol

import java.nio.BufferUnderflowException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * D-426: private texts between a member and the server of their group (docs/security/SERVER_DIRECT_MESSAGES_V1.md).
 * Group operations 29 to 33, in the frames and with the header of [CompanionGroupConfigurationCodec], and with their
 * own bodies, little-endian. Only a device that reports [CompanionFeature.SERVER_DIRECT] is asked.
 */
enum class CompanionServerDirectOperation(val wire: Int) { STATE(29), TURN(30), SEND(31), READ(32), DELIVERY(33) }

enum class CompanionServerDirectStatus(val wire: Int) {
    OK(0), UNAVAILABLE(1),
    /** Not now (State says why), or this is a gateway's own board. */
    REFUSED(2),
    /** Send: the chat started anew. Read: a serial this board did not give out in this start. */
    STALE(3),
    UNCERTAIN(4),
    /** No such chat, text or number. */
    MISSING(5),
    /** Four texts wait already, or the board has no place. */
    FULL(8),
}

/** [DELIVERED]: the server's board has it. It does not say that anyone read it. */
enum class CompanionServerDirectDelivery(val wire: Int) { WAITING(0), DELIVERED(1), FAILED(2) }

enum class CompanionServerDirectReason(val wire: Int) {
    NONE(0), EXPIRED(1), OFF(2), REMOVED(3), ENDED(4), CANCELLED(5), RESTARTED(6),
}

sealed interface CompanionServerDirectCommand {
    val operation: CompanionServerDirectOperation

    data class State(val groupId: ULong) : CompanionServerDirectCommand {
        override val operation get() = CompanionServerDirectOperation.STATE
    }
    data class Turn(val groupId: ULong, val on: Boolean) : CompanionServerDirectCommand {
        override val operation get() = CompanionServerDirectOperation.TURN
    }
    data class Send(val groupId: ULong, val tag: UInt, val text: String) : CompanionServerDirectCommand {
        override val operation get() = CompanionServerDirectOperation.SEND
        override fun toString() = "Send(redacted)"
    }
    /** The device deletes every text up to [after], which counts only with the [boot] it came with. 0, 0 the first time. */
    data class Read(val boot: UInt, val after: UInt) : CompanionServerDirectCommand {
        override val operation get() = CompanionServerDirectOperation.READ
    }
    data class Delivery(val groupId: ULong, val tag: UInt, val number: UInt) : CompanionServerDirectCommand {
        override val operation get() = CompanionServerDirectOperation.DELIVERY
    }
}

/** What an OK answer carries; every other status is the header alone. */
sealed interface CompanionServerDirectBody {
    /** [tag] names one membership's chat: with a new one the numbers start at 1 again. [lastSent] 0: none. */
    data class State(
        val groupId: ULong,
        val tag: UInt,
        val server: Boolean,
        val on: Boolean,
        val turnedOff: Boolean,
        val canSend: Boolean,
        val waiting: Int,
        val lastSent: UInt,
    ) : CompanionServerDirectBody
    data class Turn(val groupId: ULong, val on: Boolean) : CompanionServerDirectBody
    data class Sent(val groupId: ULong, val tag: UInt, val number: UInt) : CompanionServerDirectBody
    /** [skipped]: that many texts just before this one never arrived. */
    data class Text(
        val boot: UInt,
        val serial: UInt,
        val groupId: ULong,
        val tag: UInt,
        val number: UInt,
        val skipped: Int,
        val text: String,
    ) : CompanionServerDirectBody {
        override fun toString() = "Text(serial=$serial, number=$number, fields=redacted)"
    }
    data class Delivery(
        val groupId: ULong,
        val tag: UInt,
        val number: UInt,
        val state: CompanionServerDirectDelivery,
        val reason: CompanionServerDirectReason,
    ) : CompanionServerDirectBody
}

data class CompanionServerDirectResult(
    val operation: CompanionServerDirectOperation,
    val status: CompanionServerDirectStatus,
    val body: CompanionServerDirectBody? = null,
)

/** Mirrors the firmware's companion_server_direct_configuration; both follow companion_server_direct_v1.tsv. */
object CompanionServerDirectCodec {
    const val MAX_TEXT_BYTES = 80
    /** A device keeps at most this many texts waiting in one chat. */
    const val MAX_WAITING = 4
    private const val HEADER_BYTES = 8
    private const val SERVER = 1
    private const val ON = 2
    private const val TURNED_OFF = 4
    private const val CAN_SEND = 8
    private val start = byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1) // 'OTGC', version 1

    /** A group payload of one of these operations, valid or not. */
    fun owns(bytes: ByteArray): Boolean = bytes.size >= HEADER_BYTES && start.indices.all { bytes[it] == start[it] } &&
        operation(bytes) != null

    fun textValid(text: String): Boolean = text.encodeToByteArray().let {
        it.size in 1..MAX_TEXT_BYTES && it.decodeToString() == text
    }

    fun encode(command: CompanionServerDirectCommand): ByteArray? {
        val out = ByteBuffer.allocate(CompanionConfigurationCodec.MAX_PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(start).put(command.operation.wire.toByte()).putShort(0)
        when (command) {
            is CompanionServerDirectCommand.State -> out.putLong(command.groupId.toLong())
            is CompanionServerDirectCommand.Turn -> out.putLong(command.groupId.toLong()).put(if (command.on) 1 else 0)
            is CompanionServerDirectCommand.Send -> {
                if (!textValid(command.text)) return null
                val text = command.text.encodeToByteArray()
                out.putLong(command.groupId.toLong()).putInt(command.tag.toInt()).put(text.size.toByte()).put(text)
            }
            is CompanionServerDirectCommand.Read -> out.putInt(command.boot.toInt()).putInt(command.after.toInt())
            is CompanionServerDirectCommand.Delivery ->
                out.putLong(command.groupId.toLong()).putInt(command.tag.toInt()).putInt(command.number.toInt())
        }
        // The same rules as reading one: a zero group, tag or number never goes out.
        return out.array().copyOf(out.position()).takeIf { decodeCommand(it) != null }
    }

    fun decodeCommand(bytes: ByteArray): CompanionServerDirectCommand? {
        if (bytes.size < HEADER_BYTES || bytes[6] != 0.toByte()) return null
        return body(bytes) { operation ->
            when (operation) {
                CompanionServerDirectOperation.STATE -> CompanionServerDirectCommand.State(id())
                CompanionServerDirectOperation.TURN -> CompanionServerDirectCommand.Turn(id(), flag())
                CompanionServerDirectOperation.SEND -> CompanionServerDirectCommand.Send(id(), positive(), text())
                CompanionServerDirectOperation.READ -> CompanionServerDirectCommand.Read(getInt().toUInt(), getInt().toUInt())
                    .also { require(it.after == 0u || it.boot != 0u) }
                CompanionServerDirectOperation.DELIVERY -> CompanionServerDirectCommand.Delivery(id(), positive(), positive())
            }
        }
    }

    fun decodeResult(bytes: ByteArray): CompanionServerDirectResult? {
        if (bytes.size < HEADER_BYTES) return null
        val status = CompanionServerDirectStatus.entries.firstOrNull { it.wire == bytes[6].toInt() and 0xff } ?: return null
        return body(bytes) { operation ->
            CompanionServerDirectResult(operation, status,
                if (status == CompanionServerDirectStatus.OK) resultBody(operation) else null)
        }
    }

    private fun ByteBuffer.resultBody(operation: CompanionServerDirectOperation): CompanionServerDirectBody = when (operation) {
        CompanionServerDirectOperation.STATE -> {
            val group = id()
            val tag = positive()
            val flags = u8()
            val waiting = u8()
            require(flags < 2 * CAN_SEND && waiting <= MAX_WAITING)
            CompanionServerDirectBody.State(group, tag, flags and SERVER != 0, flags and ON != 0, flags and TURNED_OFF != 0,
                flags and CAN_SEND != 0, waiting, getInt().toUInt())
                .also { require(!it.canSend || it.server && it.on && !it.turnedOff) }
        }
        CompanionServerDirectOperation.TURN -> CompanionServerDirectBody.Turn(id(), flag())
        CompanionServerDirectOperation.SEND -> CompanionServerDirectBody.Sent(id(), positive(), positive())
        CompanionServerDirectOperation.READ ->
            CompanionServerDirectBody.Text(positive(), positive(), id(), positive(), positive(), u8(), text())
        CompanionServerDirectOperation.DELIVERY -> CompanionServerDirectBody.Delivery(id(), positive(), positive(),
            u8().let { wire -> CompanionServerDirectDelivery.entries.first { it.wire == wire } },
            u8().let { wire -> CompanionServerDirectReason.entries.first { it.wire == wire } }).also {
            require((it.state == CompanionServerDirectDelivery.FAILED) == (it.reason != CompanionServerDirectReason.NONE))
        }
    }

    /** The answer belongs to that command. */
    fun matches(command: CompanionServerDirectCommand, result: CompanionServerDirectResult): Boolean {
        if (result.operation != command.operation) return false
        if (result.status != CompanionServerDirectStatus.OK) return true
        val body = result.body
        return when (command) {
            is CompanionServerDirectCommand.State -> body is CompanionServerDirectBody.State && body.groupId == command.groupId
            is CompanionServerDirectCommand.Turn ->
                body is CompanionServerDirectBody.Turn && body.groupId == command.groupId && body.on == command.on
            is CompanionServerDirectCommand.Send ->
                body is CompanionServerDirectBody.Sent && body.groupId == command.groupId && body.tag == command.tag
            // A serial compares only with others of the same start of the board.
            is CompanionServerDirectCommand.Read ->
                body is CompanionServerDirectBody.Text && (body.boot != command.boot || body.serial > command.after)
            is CompanionServerDirectCommand.Delivery -> body is CompanionServerDirectBody.Delivery &&
                body.groupId == command.groupId && body.tag == command.tag && body.number == command.number
        }
    }

    private fun operation(bytes: ByteArray) =
        CompanionServerDirectOperation.entries.firstOrNull { it.wire == bytes[5].toInt() and 0xff }

    /** [read] throws for anything it does not allow; bytes left over are refused too. */
    private fun <T> body(bytes: ByteArray, read: ByteBuffer.(CompanionServerDirectOperation) -> T): T? {
        if (!owns(bytes) || bytes[7] != 0.toByte() || bytes.size > CompanionConfigurationCodec.MAX_PAYLOAD_BYTES) return null
        val operation = operation(bytes) ?: return null
        val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN).position(HEADER_BYTES) as ByteBuffer
        return try {
            buffer.read(operation).takeIf { !buffer.hasRemaining() }
        } catch (_: BufferUnderflowException) {
            null
        } catch (_: IllegalArgumentException) {
            null
        } catch (_: NoSuchElementException) {
            null
        } catch (_: java.nio.charset.CharacterCodingException) {
            null
        }
    }

    private fun ByteBuffer.u8() = get().toInt() and 0xff
    private fun ByteBuffer.flag() = u8().let { require(it <= 1); it == 1 }
    private fun ByteBuffer.id() = getLong().toULong().also { require(it != 0uL) }
    private fun ByteBuffer.positive() = getInt().toUInt().also { require(it != 0u) }
    private fun ByteBuffer.text(): String {
        val size = u8()
        require(size in 1..MAX_TEXT_BYTES && remaining() >= size)
        return ByteArray(size).also { get(it) }.decodeToString(throwOnInvalidSequence = true)
    }
}
