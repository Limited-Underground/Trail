package io.github.nbjelanovic.otclient

import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.PermissionInfo
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.CompanionDirectCommand
import io.github.nbjelanovic.otprotocol.CompanionDirectDelivery
import io.github.nbjelanovic.otprotocol.CompanionDirectOperation
import io.github.nbjelanovic.otprotocol.CompanionDirectResult
import io.github.nbjelanovic.otprotocol.CompanionDirectState
import io.github.nbjelanovic.otprotocol.CompanionDirectStatus
import io.github.nbjelanovic.otprotocol.CompanionDirectText
import io.github.nbjelanovic.otprotocol.CompanionGroupConfigurationCodec
import io.github.nbjelanovic.otprotocol.CompanionGroupDelivery
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** OT-0664: what the debug build logs, and tells the walk logger, about each text. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1TextTracerTest {
    private var now = 1_798_000_000_000L
    private val rows = mutableListOf<String>()
    private val events = mutableListOf<String>()
    private val tracer = V1TextTracer({ row ->
        assertTrue(row, MeshTrailLogKind.TEXT_STATE.accepts(row))
        rows += row.replace(" utc_ms=$now", "")
    }, { now }) { event, group, number, at ->
        assertEquals(now, at)
        events += "${event.name} ${if (group) "group" else "direct"} $number"
    }

    private val peer = CompanionDirectBinding(ByteArray(32) { (it + 1).toByte() }, ByteArray(32) { (it + 65).toByte() })
    private val model = V1DirectConversations({ now }).also { it.trace = tracer }

    private fun ready(generation: ULong = 5uL) =
        model.onResult(CompanionDirectResult.Conversation(0, CompanionDirectState.READY, generation, peer))
    private fun send(text: String) = (model.send(peer, text) as CompanionDirectCommand.Send).text.messageId
    private fun answered(status: CompanionDirectStatus = CompanionDirectStatus.OK) =
        model.onResult(CompanionDirectResult.Plain(CompanionDirectOperation.SEND, status))
    private fun phase(id: UInt, phase: CompanionDirectDelivery) =
        model.onResult(CompanionDirectResult.Delivery(0, 5uL, id, phase))
    private fun came(serial: UInt, sender: UInt) =
        model.onResult(CompanionDirectResult.Received(CompanionDirectText(0, 5uL, serial, "secret words"), sender))

    @Test fun aDirectTextKeepsItsNumberFromSentToDelivered() {
        ready()
        val first = send("secret words")
        answered()
        // D-428: queued until the first is on the other phone; it counts as sent once it goes.
        assertNull(model.send(peer, "more"))
        phase(first, CompanionDirectDelivery.DELIVERED)
        phase(first, CompanionDirectDelivery.DELIVERED)
        phase(first, CompanionDirectDelivery.COLLECTED)
        val second = (model.resendDue(peer) as CompanionDirectCommand.Send).text.messageId
        answered()
        phase(second, CompanionDirectDelivery.DELIVERED)
        assertEquals(listOf("SENT direct 1", "ACCEPTED direct 1", "DELIVERED direct 1", "SENT direct 2", "ACCEPTED direct 2",
            "DELIVERED direct 2"), events)
        assertEquals(listOf("DIRECT n=1 SENT", "DIRECT n=1 QUEUED", "DIRECT n=1 DELIVERED", "DIRECT n=1 COLLECTED",
            "DIRECT n=2 SENT", "DIRECT n=2 QUEUED", "DIRECT n=2 DELIVERED"), rows)
    }

    @Test fun aRefusedTextIsAcceptedOnlyOnceTheDeviceTakesACopy() {
        ready()
        val id = send("Hi")
        answered(CompanionDirectStatus.UNAVAILABLE)
        assertEquals(listOf("SENT direct 1"), events)
        now += 3_600
        while (model.resendDue(peer) == null) now += 1_000
        answered()
        phase(id, CompanionDirectDelivery.UNCONFIRMED)
        assertEquals(listOf("SENT direct 1", "ACCEPTED direct 1"), events)
        assertEquals(listOf("DIRECT n=1 SENT", "DIRECT n=1 FAILED", "DIRECT n=1 QUEUED", "DIRECT n=1 UNCONFIRMED"), rows)
    }

    @Test fun aReceivedTextIsReportedOnceWithACountOfItsOwn() {
        ready()
        send("Hi")
        came(1u, 40u)
        came(2u, 40u)
        came(3u, 41u)
        assertEquals(listOf("SENT direct 1", "RECEIVED direct 1", "RECEIVED direct 2"), events)
    }

    private val group = V1GroupChatStore { now }.also { it.trace = tracer }
    private val asked = mutableListOf<UInt>()
    private var writes = true
    private val session = BleGroupMessageSession(group, { true }, { (asked.size + 1).toUInt() },
        { exchange, _ -> asked += exchange; writes }, {})
    private fun reply(operation: Int, status: Int, vararg fields: Number) {
        val body = java.nio.ByteBuffer.allocate(64).order(java.nio.ByteOrder.LITTLE_ENDIAN)
            .put(byteArrayOf(0x4f, 0x54, 0x47, 0x43, 1, operation.toByte(), status.toByte(), 0))
        fields.forEach { when (it) { is Long -> body.putLong(it); is Int -> body.putInt(it); else -> body.put(it.toByte()) } }
        val result = CompanionGroupConfigurationCodec.decodeResult(body.array().copyOf(body.position()))
        assertNotNull(result)
        assertTrue(session.receive(asked.last(), result))
    }
    private fun taken(number: Int, total: Byte, noPair: Byte = 0) = reply(10, 0, 5L, number, total, noPair)

    @Test fun aGroupTextIsDeliveredOnlyWhenEveryMemberHasIt() {
        // A quick status counts like any other text.
        assertTrue(session.sendText(5uL, "Need assistance"))
        taken(9, 2)
        group.delivery(CompanionGroupDelivery(5uL, 9u, 2, 0, delivered = 1), 5uL, 9u)
        assertEquals(listOf("SENT group 1", "ACCEPTED group 1"), events)
        group.delivery(CompanionGroupDelivery(5uL, 9u, 2, 0, delivered = 2), 5uL, 9u)
        assertEquals("DELIVERED group 1", events.last())
        assertEquals(listOf("GROUP n=1 SENT", "GROUP n=1 QUEUED delivered=0 failed=0 total=2 no_pair=0",
            "GROUP n=1 QUEUED delivered=1 failed=0 total=2 no_pair=0",
            "GROUP n=1 FINAL delivered=2 failed=0 total=2 no_pair=0"), rows)
        // A member the device has no pair with did not get the next one.
        assertTrue(session.sendText(5uL, "Next"))
        taken(10, 1, noPair = 1)
        group.delivery(CompanionGroupDelivery(5uL, 10u, 1, 1, delivered = 1), 5uL, 10u)
        assertEquals(listOf("SENT group 2", "ACCEPTED group 2"), events.drop(3))
    }

    @Test fun waitingGroupTextsKeepTheirNumbersAndTheOnesThatNeverWentSaySo() {
        assertTrue(session.sendText(5uL, "One"))
        assertTrue(session.sendText(5uL, "Two"))
        assertTrue(session.sendText(5uL, "Three"))
        assertEquals(listOf("SENT group 1", "SENT group 2", "SENT group 3"), events)
        reply(10, 2)
        assertEquals("GROUP n=1 NOT_SENT", rows.last())
        assertTrue(session.sendWaiting())
        taken(9, 1)
        assertEquals("ACCEPTED group 2", events.last())
        session.dropWaiting(V1GroupSendGuard.LINK_CLOSED)
        assertEquals("GROUP n=3 NOT_SENT", rows.last())
        writes = false
        session.sendText(5uL, "Four")
        assertEquals("GROUP n=4 NOT_SENT", rows.last())
    }

    @Test fun aGroupTextTheDeviceOffersAgainIsReceivedOnce() {
        group.restarted(7u)
        repeat(2) { group.received(7u, 1u, 5uL, "0102030405060708", 11u, "secret words", 0, false) }
        assertEquals(listOf("RECEIVED group 1"), events)
        assertEquals(listOf("GROUP n=1 RECEIVED"), rows)
    }

    @Test fun aTraceThatFailsNeverReachesTheChat() {
        model.trace = V1TextTracer({ error("log") }, { now }) { _, _, _, _ -> error("event") }
        ready()
        answered().also { send("Hi") }
        answered()
        assertEquals(CompanionDirectDelivery.QUEUED, model.messages(peer).single().delivery)
    }

    @Test fun theWalkLoggerGetsOnlyTheEventItsNumberAndTime() {
        val sent = mutableListOf<Pair<Intent, String?>>()
        val app = RuntimeEnvironment.getApplication()
        val context = object : ContextWrapper(app) {
            override fun sendBroadcast(intent: Intent, receiverPermission: String?) { sent += intent to receiverPermission }
        }
        requireNotNull(context.textEventListener())(V1TextEvent.DELIVERED, true, 3, now)
        val (intent, permission) = sent.single()
        assertEquals("io.github.nbjelanovic.walklogger.permission.TEXT_EVENT", permission)
        assertEquals("io.github.nbjelanovic.walklogger.TEXT_EVENT", intent.action)
        assertEquals("io.github.nbjelanovic.walklogger", intent.`package`)
        val extras = requireNotNull(intent.extras)
        assertEquals(setOf("v", "event", "chat", "n", "utc_ms"), extras.keySet())
        assertEquals(1, extras.getInt("v"))
        assertEquals("delivered", extras.getString("event"))
        assertEquals("group", extras.getString("chat"))
        assertEquals(3, extras.getInt("n"))
        assertEquals(now, extras.getLong("utc_ms"))
        // Declared here too, for apps with the same signature only.
        val own = app.packageManager.getPackageInfo(app.packageName, PackageManager.GET_PERMISSIONS)
        assertEquals(PermissionInfo.PROTECTION_SIGNATURE, own.permissions!!.single { it.name == permission }.protection)
        assertTrue(permission in own.requestedPermissions!!)
    }

    @Test fun bothStoresShareOneTraceForTheWholeRunOfTheApp() {
        val app: Context = RuntimeEnvironment.getApplication()
        attachTextTrace(app) {}
        val first = V1GroupChatStore.process.trace
        assertNotNull(first)
        attachTextTrace(app) {}
        assertTrue(V1GroupChatStore.process.trace === first && V1DirectChatStore.process.model.trace === first)
    }
}
