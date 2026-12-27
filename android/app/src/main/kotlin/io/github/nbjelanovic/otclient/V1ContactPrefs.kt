package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalContext
import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.MeshTrailContact
import io.github.nbjelanovic.otprotocol.MeshTrailContactNames
import kotlinx.coroutines.flow.MutableStateFlow
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.util.Base64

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

/**
 * Where nicknames and mutes are kept: one private file beside the contact file, not backed up
 * ([AndroidV1ContactStorage.prefs]); tests keep it in memory.
 */
internal interface V1ContactPrefsStorage {
    /** The stored bytes; empty when there is no file yet; null when the file can't be read (never written over). */
    fun read(): ByteArray?
    fun write(bytes: ByteArray): Boolean
}

/**
 * The stored form: a "MTP1" line, then one line per nickname, "N", the device's identity key (hex) and the
 * nickname (Base64 of UTF-8), and one per muted chat, "M" and its [V1ContactPrefsRules.chatKey]. Tab-separated.
 * Identity keys are public; nothing secret and no message is kept.
 */
internal object V1ContactPrefsCodec {
    private const val HEADER = "MTP1"
    const val MAX_BYTES = 64 * 1024
    /** Nicknames and mutes together; past this a new one is refused (200 contacts, 8 chats at a time). */
    const val MAX_ENTRIES = 512
    private val peer = Regex("[0-9a-f]{64}")
    private val chat = Regex("[0-9a-f]{64}-[0-9a-f]{16}")

    fun encode(nicknames: Map<String, String>, mutes: Set<String>): ByteArray = buildString {
        append(HEADER).append('\n')
        nicknames.forEach { (key, name) ->
            append("N\t").append(key).append('\t')
                .append(Base64.getEncoder().encodeToString(name.toByteArray(Charsets.UTF_8))).append('\n')
        }
        mutes.forEach { append("M\t").append(it).append('\n') }
    }.toByteArray(Charsets.US_ASCII)

    /** Null for a file this app cannot read (another version, damage); a line that can't be read is skipped. */
    fun decode(bytes: ByteArray): Pair<Map<String, String>, Set<String>>? {
        if (bytes.isEmpty()) return emptyMap<String, String>() to emptySet()
        if (bytes.size > MAX_BYTES) return null
        val lines = bytes.toString(Charsets.US_ASCII).split('\n').filter { it.isNotEmpty() }
        if (lines.firstOrNull() != HEADER) return null
        val nicknames = LinkedHashMap<String, String>()
        val mutes = LinkedHashSet<String>()
        for (line in lines.drop(1)) {
            val f = line.split('\t')
            when {
                f.size == 3 && f[0] == "N" && peer.matches(f[1]) -> {
                    val name = try {
                        Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(Base64.getDecoder().decode(f[2])))
                            .toString()
                    } catch (_: Exception) { null }
                    V1ContactPrefsRules.clean(name)?.let { nicknames[f[1]] = it }
                }
                f.size == 2 && f[0] == "M" && chat.matches(f[1]) -> mutes += f[1]
            }
        }
        return nicknames to mutes
    }
}

/** Nicknames and mutes read once from [storage] and written back whole on each change. */
internal class StoredV1ContactPrefs(private val storage: V1ContactPrefsStorage) : V1ContactPrefs {
    private val nicknames = LinkedHashMap<String, String>()
    private val mutes = LinkedHashSet<String>()
    private var loaded = false
    /** The stored file could not be read: it is kept as it is, and changes are refused. */
    var readOnly = false
        private set

    private fun load() {
        if (loaded) return
        loaded = true
        val stored = storage.read()?.let(V1ContactPrefsCodec::decode)
        if (stored == null) { readOnly = true; return }
        nicknames.putAll(stored.first)
        mutes.addAll(stored.second)
    }

    /** Applies [edit] and writes the result; on any failure nothing changes (false). */
    private fun change(edit: (MutableMap<String, String>, MutableSet<String>) -> Unit): Boolean {
        load()
        if (readOnly) return false
        val nextNames = LinkedHashMap(nicknames)
        val nextMutes = LinkedHashSet(mutes)
        edit(nextNames, nextMutes)
        if (nextNames.size + nextMutes.size > V1ContactPrefsCodec.MAX_ENTRIES) return false
        val bytes = V1ContactPrefsCodec.encode(nextNames, nextMutes)
        if (bytes.size > V1ContactPrefsCodec.MAX_BYTES || !storage.write(bytes)) return false
        nicknames.clear(); nicknames.putAll(nextNames)
        mutes.clear(); mutes.addAll(nextMutes)
        V1ContactsRevision.bump()
        return true
    }

    @Synchronized
    override fun nickname(peer: ByteArray): String? { load(); return nicknames[V1ContactPrefsRules.peerKey(peer)] }

    @Synchronized
    override fun setNickname(peer: ByteArray, name: String?): Boolean {
        val clean = V1ContactPrefsRules.clean(name)
        if (clean == null && !name.isNullOrBlank()) return false
        val key = V1ContactPrefsRules.peerKey(peer)
        return change { names, _ -> if (clean == null) names.remove(key) else names[key] = clean }
    }

    @Synchronized
    override fun muted(chat: CompanionDirectBinding): Boolean { load(); return V1ContactPrefsRules.chatKey(chat) in mutes }

    @Synchronized
    override fun setMuted(chat: CompanionDirectBinding, muted: Boolean): Boolean {
        val key = V1ContactPrefsRules.chatKey(chat)
        return change { _, set -> if (muted) set += key else set -= key }
    }

    @Synchronized
    override fun forget(peer: ByteArray): Boolean {
        val device = V1ContactPrefsRules.peerKey(peer)
        return change { names, set -> names.remove(device); set.removeAll { it.startsWith("$device-") } }
    }
}

/** One store per app process, shared by the screens and the chat notifications. */
internal object V1ContactPrefsStore {
    @Volatile private var instance: V1ContactPrefs? = null

    fun process(context: Context): V1ContactPrefs = instance ?: synchronized(this) {
        instance ?: StoredV1ContactPrefs(AndroidV1ContactStorage(context.applicationContext).prefs).also { instance = it }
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
    return remember(context) { V1ContactPrefsStore.process(context) }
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
    /**
     * The device's own name, as the contact memory holds it; null when none has arrived yet. One changed to look like
     * another contact is "Board A (now Ana)" (D-423, [MeshTrailContactNames.shown]).
     */
    fun deviceName(peer: ByteArray, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs? = null): String? =
        contacts.firstOrNull { it.sameKey(peer) }?.takeIf { it.name.isNotBlank() }
            ?.let { MeshTrailContactNames.shown(it, contacts, nicknames(prefs)) }

    private fun nicknames(prefs: V1ContactPrefs?): (ByteArray) -> String? = { prefs?.nickname(it) }

    /**
     * D-423: the contact this one looks like since its device changed its name, for the warning; null: none, or the
     * person gave it a nickname, which is what is shown.
     */
    fun lookalike(peer: ByteArray, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String? =
        if (prefs?.nickname(peer) != null) null
        else contacts.firstOrNull { it.sameKey(peer) }?.let { MeshTrailContactNames.lookalike(it, contacts, nicknames(prefs)) }

    /** The person's nickname, else the device's own name; null when neither is known. */
    fun personName(peer: ByteArray, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String? =
        prefs?.nickname(peer) ?: deviceName(peer, contacts, prefs)

    /** A chat's: the nickname, else [V1DirectChatRules.peerName] (contact memory, then the reported name); null: none. */
    fun chatName(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String? =
        prefs?.nickname(chat.binding.peer) ?: deviceNameOf(chat, contacts, prefs)

    /** What a chat is called on screen: [chatName], else "Chat with" its Device ID. */
    fun chatTitle(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs?): String =
        chatName(chat, contacts, prefs) ?: V1DirectChatRules.name(chat.binding)

    /** The device's own name for Chat options' "Their device's name": the remembered one, else the reported one. */
    fun deviceNameOf(chat: V1DirectChatEntry, contacts: List<MeshTrailContact>, prefs: V1ContactPrefs? = null): String? =
        V1DirectChatRules.peerName(chat.binding, chat.deviceName, contacts, nicknames(prefs))

    /** The letter in the round mark beside a name. */
    fun initial(name: String): String =
        name.trim().takeIf { it.isNotEmpty() }?.let { String(Character.toChars(it.codePointAt(0))).uppercase() } ?: "?"
}

/** D-285 item 7: a muted chat stays quiet, except Need assistance, which always comes through. */
internal object V1ChatMute {
    fun notifies(urgent: Boolean, muted: Boolean): Boolean = urgent || !muted
}
