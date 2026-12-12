package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalContext
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import kotlinx.coroutines.flow.MutableStateFlow
import java.security.MessageDigest

/**
 * I-337, I-336: what this phone keeps about a person beside the contact memory. A nickname only the person sees
 * (D-290: names are not unique; the device's own name stays stored, and the lookalike check keeps comparing that),
 * and Mute notifications for one chat (D-285 item 7: Need assistance always comes through). Phone-local, never sent.
 */
internal interface V1ContactPrefs {
    fun nickname(peer: ByteArray): String?
    /** A null or blank [name] removes the nickname. False when nothing was saved. */
    fun setNickname(peer: ByteArray, name: String?): Boolean
    /** Per chat: a new chat with the same device starts with notifications on. */
    fun muted(chat: CompanionDirectBinding): Boolean
    fun setMuted(chat: CompanionDirectBinding, muted: Boolean): Boolean
    /** Remove from contacts: the nickname and every mute kept for this device go too. */
    fun forget(peer: ByteArray): Boolean
}

internal object V1ContactPrefsRules {
    /** A nickname fits where a device's own name fits. */
    const val MAX_NICKNAME_BYTES = V1ContactMemory.MAX_NAME_BYTES
    const val MAX_NICKNAME_CHARS = 32

    /** What the nickname box accepts while typing: no control characters, at most 32 characters. */
    fun limit(input: String): String {
        val text = input.filterNot { it.isISOControl() }
        return if (text.codePointCount(0, text.length) <= MAX_NICKNAME_CHARS) text
            else text.substring(0, text.offsetByCodePoints(0, MAX_NICKNAME_CHARS))
    }

    /** The nickname to keep, or null when there is none to keep (blank, or not a name this phone stores). */
    fun clean(input: String?): String? {
        val text = input?.trim().orEmpty()
        return text.takeIf {
            it.isNotEmpty() && it.none(Char::isISOControl) && it.codePointCount(0, it.length) <= MAX_NICKNAME_CHARS &&
                V1ContactMemory.nameFits(it)
        }
    }

    fun peerKey(peer: ByteArray): String = peer.joinToString("") { "%02x".format(it.toInt() and 0xff) }

    /** The chat's own key: the device, and a short digest of this chat's scope (so a later chat is a new one). */
    fun chatKey(chat: CompanionDirectBinding): String {
        val scope = MessageDigest.getInstance("SHA-256").digest(chat.scope).copyOfRange(0, 8)
        return peerKey(chat.peer) + "-" + peerKey(scope)
    }
}

/** Rises whenever a nickname, a mute or the contact list changes on this phone, so the screens read them again. */
internal object V1ContactsRevision {
    val value = MutableStateFlow(0)
    fun bump() { value.value = value.value + 1 }
}

internal class AndroidV1ContactPrefs(context: Context) : V1ContactPrefs {
    private val preferences = context.applicationContext.getSharedPreferences(FILE, Context.MODE_PRIVATE)

    override fun nickname(peer: ByteArray): String? =
        V1ContactPrefsRules.clean(preferences.getString(NICK + V1ContactPrefsRules.peerKey(peer), null))

    override fun setNickname(peer: ByteArray, name: String?): Boolean {
        val key = NICK + V1ContactPrefsRules.peerKey(peer)
        val clean = V1ContactPrefsRules.clean(name)
        if (clean == null && !name.isNullOrBlank()) return false
        val editor = preferences.edit()
        if (clean == null) editor.remove(key) else editor.putString(key, clean)
        return editor.commit().also { if (it) V1ContactsRevision.bump() }
    }

    override fun muted(chat: CompanionDirectBinding): Boolean =
        preferences.getBoolean(MUTE + V1ContactPrefsRules.chatKey(chat), false)

    override fun setMuted(chat: CompanionDirectBinding, muted: Boolean): Boolean {
        val key = MUTE + V1ContactPrefsRules.chatKey(chat)
        val editor = preferences.edit()
        if (muted) editor.putBoolean(key, true) else editor.remove(key)
        return editor.commit().also { if (it) V1ContactsRevision.bump() }
    }

    override fun forget(peer: ByteArray): Boolean {
        val device = V1ContactPrefsRules.peerKey(peer)
        val editor = preferences.edit()
        preferences.all.keys.filter { it == NICK + device || it.startsWith("$MUTE$device-") }.forEach(editor::remove)
        return editor.commit().also { if (it) V1ContactsRevision.bump() }
    }

    private companion object {
        const val FILE = "v1-contact-prefs"
        const val NICK = "nick-"
        const val MUTE = "mute-"
    }
}

/** The phone's contact memory as the screens read it (D-271 DESIGN.md 5.1); Remove from contacts (D-285 item 8). */
internal interface V1ContactBook {
    fun contacts(): List<MeshTrailContact>
    fun remove(peer: ByteArray): Boolean
}

/** The same memory the chat service fills; its file is read here too when the app opens before the service. */
internal class ProcessV1ContactBook(context: Context) : V1ContactBook {
    private val memory = V1DirectChatStore.process.contacts

    init { memory.attach(AndroidV1ContactStorage(context.applicationContext)) }

    override fun contacts(): List<MeshTrailContact> = memory.all()

    override fun remove(peer: ByteArray): Boolean = memory.remove(peer).also { if (it) V1ContactsRevision.bump() }
}

/** Tests and previews supply their own. */
internal val LocalV1ContactPrefs = staticCompositionLocalOf<V1ContactPrefs?> { null }
internal val LocalV1ContactBook = staticCompositionLocalOf<V1ContactBook?> { null }

@Composable
internal fun rememberV1ContactPrefs(): V1ContactPrefs {
    LocalV1ContactPrefs.current?.let { return it }
    val context = LocalContext.current
    return remember(context) { AndroidV1ContactPrefs(context) }
}

@Composable
internal fun rememberV1ContactBook(): V1ContactBook {
    LocalV1ContactBook.current?.let { return it }
    val context = LocalContext.current
    return remember(context) { ProcessV1ContactBook(context) }
}

/**
 * Names on the chat screens and in notifications (D-287, D-290), in one order everywhere: the person's nickname,
 * then the device's own name in the contact memory, then (for a chat) the name its board reports now
 * ([V1DirectChatRules.peerName]), then "Chat with" the Device ID ([V1DirectChatRules.name]) or the Device ID.
 */
internal object V1ContactNames {
    /** The device's own name, as the contact memory holds it; null when none has arrived yet. */
    fun deviceName(peer: ByteArray, contacts: List<MeshTrailContact>): String? =
        contacts.firstOrNull { it.sameKey(peer) }?.name?.takeIf { it.isNotBlank() }

    /** The person's nickname, else the device's own name; null when neither is known. */
    fun personName(peer: ByteArray, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String? =
        prefs?.nickname(peer) ?: deviceName(peer, contacts)

    /** A chat's: the nickname, else [V1DirectChatRules.peerName] (contact memory, then the reported name); null: none. */
    fun chatName(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String? =
        prefs?.nickname(chat.binding.peer) ?: V1DirectChatRules.peerName(chat.binding, chat.deviceName, contacts)

    /** What a chat is called on screen: [chatName], else "Chat with" its Device ID. */
    fun chatTitle(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String =
        chatName(chat, contacts, prefs) ?: V1DirectChatRules.name(chat.binding)

    /** The device's own name for Chat options' "Their device's name": the remembered one, else the reported one. */
    fun deviceNameOf(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>): String? =
        V1DirectChatRules.peerName(chat.binding, chat.deviceName, contacts)

    /** The letter in the round mark beside a name. */
    fun initial(name: String): String =
        name.trim().takeIf { it.isNotEmpty() }?.let { String(Character.toChars(it.codePointAt(0))).uppercase() } ?: "?"
}

/** D-285 item 7: a muted chat stays quiet, except Need assistance, which always comes through. */
internal object V1ChatMute {
    fun notifies(urgent: Boolean, muted: Boolean): Boolean = urgent || !muted
}
