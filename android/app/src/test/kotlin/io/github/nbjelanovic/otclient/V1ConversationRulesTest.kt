package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionQuickStatus
import java.time.ZoneOffset
import java.util.Locale
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** Task 3: unread mark, Need assistance banner, times and the length counter. */
class V1ConversationRulesTest {
    private val sent = V1ConversationText("On my way", "Delivered", incoming = false, id = 1)
    private val late = V1ConversationText("Late 8", "Received", incoming = true, id = 2)
    private val help = V1ConversationText("Need assistance", "Received", incoming = true, id = 3,
        quickStatus = CompanionQuickStatus.NEED_ASSISTANCE)
    private val ok = V1ConversationText("I'm OK", "Received", incoming = true, id = 4,
        quickStatus = CompanionQuickStatus.OK)
    private val history = listOf(sent, late, help, ok)

    @Test fun onlyReceivedMessagesAfterTheReadMarkAreUnread() {
        assertEquals(listOf(late, help, ok), V1ConversationRules.unread(history, 0))
        assertEquals(listOf(help, ok), V1ConversationRules.unread(history, 2))
        assertEquals(emptyList(), V1ConversationRules.unread(history, 4))
        assertEquals(4L, V1ConversationRules.newestIncoming(history))
        assertEquals(0L, V1ConversationRules.newestIncoming(listOf(sent)))
    }

    @Test fun aReadMarkBeyondTheHistoryMeansTheHistoryStartedAgain() {
        assertEquals(0L, V1ConversationRules.effectiveSeen(history, 99))
        assertEquals(listOf(late, help, ok), V1ConversationRules.unread(history, 99))
        assertEquals(0L, V1ConversationRules.effectiveSeen(emptyList(), 5))
    }

    @Test fun theBannerShowsTheNewestUnseenNeedAssistanceOnly() {
        assertEquals(help, V1ConversationRules.pendingAssistance(history, 0))
        assertEquals(help, V1ConversationRules.pendingAssistance(history, 2))
        assertNull(V1ConversationRules.pendingAssistance(history, 3))
        assertNull(V1ConversationRules.pendingAssistance(listOf(sent, late, ok), 0))
        // A sent "Need assistance" is the person's own message, not a request to them.
        assertNull(V1ConversationRules.pendingAssistance(listOf(help.copy(incoming = false)), 0))
    }

    @Test fun timesShowTheClockTodayAndTheDateOtherwise() {
        val now = 1_764_510_000_000L // 2025-11-30 13:40 UTC
        assertEquals("", V1ConversationRules.timeLabel(0L, now, ZoneOffset.UTC, Locale.UK))
        assertEquals("13:20", V1ConversationRules.timeLabel(now - 20 * 60_000L, now, ZoneOffset.UTC, Locale.UK))
        assertEquals("29 Nov 13:40", V1ConversationRules.timeLabel(now - 24 * 3_600_000L, now, ZoneOffset.UTC, Locale.UK))
    }

    @Test fun theCounterCountsWhatTheDeviceCounts() {
        assertEquals("0/86", V1ConversationRules.counter(""))
        assertEquals("5/86", V1ConversationRules.counter("Hello"))
        assertEquals("6/86", V1ConversationRules.counter("界界"))
    }

    @Test fun oneToOneTextsStopAt86BytesSoTheyFitOneRadioFrame() {
        // D-309 (I-030): 154-byte radio frame - 60 Packet-v1 bytes - 8 envelope bytes.
        for (text in listOf("x".repeat(86), "界".repeat(28) + "xx", "🚲".repeat(21) + "xx")) {
            assertEquals(86, text.encodeToByteArray().size)
            assertNull(V1TextComposer.refusal(text))
            assertNull(V1DirectChatRules.refusal(text))
            assertEquals("86/86", V1DirectChatRules.counter(text))
        }
        for (text in listOf("x".repeat(87), "界".repeat(29), "🚲".repeat(21) + "xxx")) {
            assertEquals(87, text.encodeToByteArray().size)
            assertEquals("Shorten your message before sending.", V1TextComposer.refusal(text))
            assertEquals("Shorten your message before sending.", V1DirectChatRules.refusal(text))
        }
    }

    @Test fun notificationsKeepTheTextOffTheLockScreen() {
        val text = V1MessageNotificationContent.of(V1ReceivedTextEntry(2, 4097u, 1uL, "Late 8"))
        assertEquals(V1_PAIRED_CONVERSATION_NAME, text.title)
        assertEquals("Late 8", text.text)
        assertEquals("New message", text.lockScreenText)
        assertFalse(text.urgent)
        assertFalse("Late 8" in text.toString())
        val status = V1MessageNotificationContent.of(V1ReceivedTextEntry(3, 0u, 0uL, "Need assistance", status = 2))
        assertEquals("Quick status: Need assistance", status.text)
        // I-222: a Need assistance is a fixed status, so it is readable on the lock screen.
        assertEquals("Need assistance", status.lockScreenText)
        assertTrue(status.urgent)
    }
}
