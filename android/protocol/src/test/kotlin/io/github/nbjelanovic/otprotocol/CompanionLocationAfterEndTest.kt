package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull

/** I-538: OTDC 30 (end a chat, keep its location link), 31 (open it again) and the state "ended" (5). */
class CompanionLocationAfterEndTest {
    private val peer = ByteArray(32) { (it + 1).toByte() }
    private val scope = ByteArray(32) { (it + 0x41).toByte() }
    private val binding = CompanionDirectBinding(peer, scope)

    @Test fun endAndReopenNameTheirOperations() {
        for ((command, op) in listOf(CompanionDirectCommand.End(binding) to 7,
            CompanionDirectCommand.End(binding, keepLocation = true) to 30, CompanionDirectCommand.Reopen(binding) to 31)) {
            val bytes = assertNotNull(CompanionDirectConfigurationCodec.encode(command))
            assertEquals(72, bytes.size)
            assertEquals(op, bytes[5].toInt())
            assertEquals(command, CompanionDirectConfigurationCodec.decodeCommand(bytes))
        }
    }

    @Test fun anEndedChatIsReadWithOrWithoutKeys() {
        for (generation in listOf(0, 7)) {
            val result = CompanionDirectConfigurationCodec.decodeResult(read(5, generation, "Ana"))
            assertEquals(CompanionDirectResult.Conversation(2, CompanionDirectState.ENDED, generation.toULong(), binding, "Ana"), result)
        }
        assertNull(CompanionDirectConfigurationCodec.decodeResult(read(6, 7, "")), "an unknown state")
        assertNull(CompanionDirectConfigurationCodec.decodeResult(read(3, 0, "")), "Ready needs keys as before")
    }

    @Test fun onlyADeviceThatSaysSoHasIt() {
        assertEquals(19, CompanionFeature.LOCATION_AFTER_END.bit)
        assertEquals(0uL, CompanionFeature.BEFORE_VERSION_CHECK and CompanionFeature.LOCATION_AFTER_END.mask)
    }

    private fun read(state: Int, generation: Int, name: String) = ByteArray(84 + name.length).also {
        "OTDC".encodeToByteArray().copyInto(it); it[4] = 1; it[5] = 6
        it[8] = 2; it[9] = state.toByte(); it[10] = name.length.toByte(); it[12] = generation.toByte()
        peer.copyInto(it, 20); scope.copyInto(it, 52); name.encodeToByteArray().copyInto(it, 84)
    }
}
