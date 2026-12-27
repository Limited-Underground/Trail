package io.github.nbjelanovic.otprotocol

import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.CodingErrorAction
import java.security.MessageDigest
import java.text.Normalizer
import java.util.Locale

/**
 * D-271 (DESIGN.md 4.2): a discovery reply's token, `SHA-256("MeshTrail reply v1" || identity key || probe ID ||
 * salt)` cut to 10 bytes. The phone recognises a remembered contact in the Add a person list by computing it for
 * each remembered key. Vectors: tests/fixtures/discovery_v1.tsv (`token` rows).
 */
object MeshTrailReplyToken {
    const val KEY_BYTES = 32
    const val PROBE_BYTES = 4
    const val SALT_BYTES = 8
    const val TOKEN_BYTES = 10
    private val domain = "MeshTrail reply v1".encodeToByteArray()

    /** The token, or null for wrong sizes. */
    fun of(key: ByteArray, probe: ByteArray, salt: ByteArray): ByteArray? {
        if (key.size != KEY_BYTES || probe.size != PROBE_BYTES || salt.size != SALT_BYTES) return null
        val digest = MessageDigest.getInstance("SHA-256").run {
            update(domain); update(key); update(probe); update(salt); digest()
        }
        return digest.copyOf(TOKEN_BYTES)
    }

    /** True if [key] is the key behind this reply (all 80 bits). */
    fun matches(key: ByteArray, probe: ByteArray, salt: ByteArray, token: ByteArray): Boolean {
        val expected = of(key, probe, salt) ?: return false
        return token.size == TOKEN_BYTES && MessageDigest.isEqual(expected, token)
    }
}

/**
 * D-271 (DESIGN.md 5.1, SR-14): public names in people nearby. The same rules as the board
 * (`opentrail::protocol::discovery::valid_name`): well-formed UTF-8, 1..max bytes, no control, line or paragraph
 * separator, noncharacter, format (Cf) or default-ignorable code point, no leading or trailing space.
 * Vectors: tests/fixtures/discovery_v1.tsv (`name` rows).
 */
object MeshTrailPublicName {
    /** The longest name in a discovery reply. */
    const val REPLY_BYTES = 20
    /** The longest name in a chat request. */
    const val REQUEST_BYTES = 13

    private val hidden = intArrayOf(
        0x00ad, 0x00ad, 0x034f, 0x034f, 0x0600, 0x0605, 0x061c, 0x061c, 0x06dd, 0x06dd, 0x070f, 0x070f,
        0x0890, 0x0891, 0x08e2, 0x08e2, 0x115f, 0x1160, 0x17b4, 0x17b5, 0x180b, 0x180f, 0x200b, 0x200f,
        0x202a, 0x202e, 0x2060, 0x206f, 0x3164, 0x3164, 0xfe00, 0xfe0f, 0xfeff, 0xfeff, 0xffa0, 0xffa0,
        0xfff0, 0xfffb, 0x110bd, 0x110bd, 0x110cd, 0x110cd, 0x13430, 0x1343f, 0x1bca0, 0x1bca3,
        0x1d173, 0x1d17a, 0xe0000, 0xe0fff,
    )

    /** A character no public name may contain. */
    fun forbidden(c: Int): Boolean {
        if (c <= 0x1f || c in 0x7f..0x9f || c == 0x2028 || c == 0x2029) return true
        if (c in 0xfdd0..0xfdef || (c and 0xfffe) == 0xfffe) return true
        var i = 0
        while (i < hidden.size) {
            if (c in hidden[i]..hidden[i + 1]) return true
            i += 2
        }
        return false
    }

    fun valid(bytes: ByteArray, max: Int = REPLY_BYTES): Boolean {
        if (bytes.isEmpty() || bytes.size > max || bytes.first() == 0x20.toByte() || bytes.last() == 0x20.toByte()) {
            return false
        }
        val text = try {
            Charsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(bytes)).toString()
        } catch (_: CharacterCodingException) {
            return false
        }
        return text.codePoints().noneMatch(::forbidden)
    }

    fun valid(name: String, max: Int = REPLY_BYTES): Boolean =
        !name.codePoints().anyMatch { it in 0xd800..0xdfff } && valid(name.toByteArray(Charsets.UTF_8), max)
}

/**
 * D-271 (DESIGN.md 5.1, SR-14): the form two public names are compared in. NFKC; invisible characters (controls,
 * zero-width, bidi marks, every [MeshTrailPublicName.forbidden] one) dropped; any run of spaces (no-break, ideographic,
 * doubled) one space, none at the ends; case folded; then the UTS #39 confusable skeleton (Unicode confusables.txt,
 * see the resource header for its version): "Ana" written with a Cyrillic A, "ANA" and "Ana\u00A0" all compare
 * equal to "Ana". Only for comparing; never shown.
 */
object MeshTrailNameSkeleton {
    private val table: Map<Int, String> by lazy {
        val stream = MeshTrailNameSkeleton::class.java.getResourceAsStream("meshtrail_confusables.txt")
            ?: error("meshtrail_confusables.txt missing")
        stream.bufferedReader(Charsets.US_ASCII).useLines { lines ->
            lines.filter { it.isNotEmpty() && !it.startsWith("#") }.associate { line ->
                val (source, target) = line.split('\t')
                val mapped = StringBuilder()
                target.split(' ').forEach { mapped.appendCodePoint(it.toInt(16)) }
                source.toInt(16) to mapped.toString()
            }
        }
    }

    private fun fold(text: String) = text.uppercase(Locale.ROOT).lowercase(Locale.ROOT)

    private fun space(c: Int) = Character.isWhitespace(c) || Character.isSpaceChar(c)

    /** NFKC, without invisible characters, spaces collapsed and trimmed. */
    private fun prepared(name: String): String {
        val nfkc = Normalizer.normalize(name, Normalizer.Form.NFKC)
        val out = StringBuilder(nfkc.length)
        var pendingSpace = false
        nfkc.codePoints().forEach { c ->
            when {
                space(c) -> pendingSpace = out.isNotEmpty()
                MeshTrailPublicName.forbidden(c) -> Unit
                else -> {
                    if (pendingSpace) out.append(' ')
                    pendingSpace = false
                    out.appendCodePoint(c)
                }
            }
        }
        return out.toString()
    }

    private fun map(text: String): String {
        val decomposed = Normalizer.normalize(text, Normalizer.Form.NFD)
        val mapped = StringBuilder(decomposed.length)
        decomposed.codePoints().forEach { c ->
            val target = table[c]
            if (target != null) mapped.append(target) else mapped.appendCodePoint(c)
        }
        return Normalizer.normalize(mapped.toString(), Normalizer.Form.NFD)
    }

    /** The case-folded skeleton: "ANA", "Ana" and "\u0410na" (Cyrillic A) give the same. */
    fun of(name: String): String = map(fold(prepared(name)))

    /**
     * The forms a name is compared in: the case-folded skeleton, and the skeleton taken before case folding, which
     * keeps a capital I looking like a small l ("PauI" and "Paul").
     */
    fun forms(name: String): Set<String> {
        val clean = prepared(name)
        return setOf(map(fold(clean)), Normalizer.normalize(fold(map(clean)), Normalizer.Form.NFD))
    }

    /** Two names a person could take for each other. An empty name (after cleaning) is like no other. */
    fun same(a: String, b: String): Boolean {
        val fa = forms(a)
        if ("" in fa) return false
        return forms(b).any { it in fa }
    }
}

/** How a contact was first added (D-271 DESIGN.md 4.1, 6). */
enum class MeshTrailContactSource { NEARBY, QR, CODE }

/**
 * D-271 (DESIGN.md 5.1): a board this phone completed a chat with. [key] is the board's identity key; [name] the
 * device's own name, the first one it sent inside a chat's authenticated session (D-287; empty until then). There is
 * no Verified (D-289).
 */
class MeshTrailContact(
    key: ByteArray,
    val name: String,
    val firstSeenMillis: Long,
    val source: MeshTrailContactSource,
    /** D-423: the names this contact had before, once its device changed its name; null: never changed. */
    val change: MeshTrailNameChange? = null,
) {
    private val k = key.copyOf()
    val key: ByteArray get() = k.copyOf()
    val deviceId: String? get() = MeshTrailDeviceId.of(k)
    fun sameKey(other: ByteArray) = MessageDigest.isEqual(k, other)
    fun recognises(probe: ByteArray, salt: ByteArray, token: ByteArray) = MeshTrailReplyToken.matches(k, probe, salt, token)
    fun copy(name: String = this.name, change: MeshTrailNameChange? = this.change) =
        MeshTrailContact(k, name, firstSeenMillis, source, change)
    override fun equals(other: Any?) = other is MeshTrailContact && k.contentEquals(other.k) && name == other.name &&
        firstSeenMillis == other.firstSeenMillis && source == other.source && change == other.change
    override fun hashCode() = listOf(k.contentHashCode(), name, firstSeenMillis, source, change).hashCode()
    override fun toString() = "MeshTrailContact(source=$source, redacted)"
}

/**
 * D-423: what is kept about a contact whose device changed its name. [formers]: names the person knew it by before,
 * oldest first, each taken only while it looked like no other contact's; [times]: when the last changes were taken,
 * oldest first (the newest is when it got its present name).
 */
data class MeshTrailNameChange(val formers: List<String>, val times: List<Long>) {
    init { require(formers.size in 1..MeshTrailContactNames.MAX_FORMERS && times.size in 1..MeshTrailContactNames.PER_DAY) }
    override fun toString() = "MeshTrailNameChange(formers=${formers.size}, times=${times.size})"
}

/**
 * D-423: a contact takes the new name its device sent inside the chat's authenticated session. The key stays the
 * identity; these rules keep a new name from making one contact look like another.
 */
object MeshTrailContactNames {
    /** The first name the person knew it by, and the last ones. */
    const val MAX_FORMERS = 3
    /** Name changes taken from one device in [DAY_MILLIS]; a later one waits. */
    const val PER_DAY = 5
    const val DAY_MILLIS = 24L * 60 * 60 * 1_000

    /** False while this device has used up its changes. A time ahead of the clock (it was set back) does not count. */
    fun mayChange(contact: MeshTrailContact, nowMillis: Long): Boolean =
        contact.change?.times.orEmpty().count { nowMillis - it in 0 until DAY_MILLIS } < PER_DAY

    /** [contact] with its device's new [name]. */
    fun changed(contact: MeshTrailContact, name: String, contacts: List<MeshTrailContact>, nowMillis: Long,
        nickname: (ByteArray) -> String? = { null }): MeshTrailContact {
        val before = contact.change?.formers.orEmpty()
        // A name that looked like another contact's is never one the person knew this device by.
        val formers = if (before.isNotEmpty() && lookalike(contact, contacts, nickname) != null) before
            else before - contact.name + contact.name
        return contact.copy(name, MeshTrailNameChange(
            if (formers.size <= MAX_FORMERS) formers else listOf(formers.first()) + formers.takeLast(MAX_FORMERS - 1),
            (contact.change?.times.orEmpty() + nowMillis).takeLast(PER_DAY)))
    }

    /**
     * The other contact [contact] looks like since it changed its name, as the person knows that one; null: none. Only
     * a changed name is judged: two people may both be called David from the start (D-290). It is compared with the
     * other contacts' names (when they had them first), the names they had before, and the person's own nicknames.
     */
    fun lookalike(contact: MeshTrailContact, contacts: List<MeshTrailContact>, nickname: (ByteArray) -> String? = { null }): String? {
        val change = contact.change ?: return null
        // Back to a name the person knew this device by.
        if (change.formers.any { MeshTrailNameSkeleton.same(it, contact.name) }) return null
        for (other in contacts) {
            if (other.sameKey(contact.key)) continue
            nickname(other.key)?.takeIf { like(it, contact.name) }?.let { return it }
            val since = other.change?.times?.last() ?: other.firstSeenMillis
            if (other.name.isNotEmpty() && since <= change.times.last() && like(other.name, contact.name)) return other.name
            other.change?.formers?.firstOrNull { like(it, contact.name) }?.let { return it }
        }
        return null
    }

    /**
     * What a contact is called: its name; one that now looks like another contact keeps the name the person knows
     * first, "Board A (now Ana)", so it is never shown as the other one anywhere, a notification included.
     */
    fun shown(contact: MeshTrailContact, contacts: List<MeshTrailContact>, nickname: (ByteArray) -> String? = { null }): String =
        if (lookalike(contact, contacts, nickname) == null) contact.name
        else "${checkNotNull(contact.change).formers.last()} (now ${contact.name})"

    /** [name] can be taken for [known], also with something in brackets after it (the form [shown] uses). */
    private fun like(known: String, name: String): Boolean {
        if (MeshTrailNameSkeleton.same(known, name)) return true
        val bracket = name.indexOfFirst { it == '(' || it == '\uFF08' }
        return bracket > 0 && MeshTrailNameSkeleton.same(known, name.substring(0, bracket))
    }
}

/** What the Add a person list shows next to a name (DESIGN.md 4.1, 5.1). */
sealed interface MeshTrailPersonMark {
    /**
     * A remembered contact. [renamed]: it now uses a name that does not compare the same as the one the person knows
     * it by.
     */
    data class Known(val contactName: String, val renamed: Boolean = false) : MeshTrailPersonMark
    /** The name looks like a contact's, but the key behind it is another one. */
    data class Lookalike(val contactName: String) : MeshTrailPersonMark
    /** Nobody this phone knows. */
    data object Unknown : MeshTrailPersonMark
}

/** One person in the Add a person list. */
data class MeshTrailNearbyPerson(
    val heard: CompanionDirectResult.Heard,
    val mark: MeshTrailPersonMark,
    /** Another unknown entry uses a name that compares the same ("Two devices use this name"). */
    val sharesName: Boolean,
)

/** D-271 (DESIGN.md 4.1, 5.1): marks for the people a search heard, from the phone's contact memory. */
object MeshTrailPeopleNearby {
    /**
     * The key behind the reply (its token) decides Known. A known device using the name the person knows it by is
     * just that, even if another contact has the same name. Otherwise a name that compares the same as another
     * contact's gets the lookalike warning: a known device that takes another contact's name is shown as "Not the
     * device you know as …", never as Known. Contacts without a name are matched by key only. No Verified (D-289).
     * D-423: the same for a contact that changed its name to one that looks like another contact's, and for a device
     * using a name another contact had before.
     */
    fun mark(heard: CompanionDirectResult.Heard, contacts: List<MeshTrailContact>): MeshTrailPersonMark {
        val owner = contacts.firstOrNull { it.recognises(heard.probe, heard.salt, heard.token) }
        if (owner != null && owner.name.isNotEmpty() && MeshTrailNameSkeleton.same(owner.name, heard.name)) {
            return MeshTrailContactNames.lookalike(owner, contacts)?.let { MeshTrailPersonMark.Lookalike(it) }
                ?: MeshTrailPersonMark.Known(owner.name)
        }
        contacts.firstOrNull { other ->
            other.name.isNotEmpty() && (owner == null || !other.sameKey(owner.key)) &&
                MeshTrailNameSkeleton.same(other.name, heard.name)
        }?.let { return MeshTrailPersonMark.Lookalike(it.name) }
        val ownFormer = owner?.change?.formers.orEmpty().any { MeshTrailNameSkeleton.same(it, heard.name) }
        if (!ownFormer) contacts.forEach { other ->
            if (owner == null || !other.sameKey(owner.key)) {
                other.change?.formers?.firstOrNull { MeshTrailNameSkeleton.same(it, heard.name) }
                    ?.let { return MeshTrailPersonMark.Lookalike(it) }
            }
        }
        if (owner == null) return MeshTrailPersonMark.Unknown
        val renamed = owner.name.isNotEmpty() && !MeshTrailNameSkeleton.same(owner.name, heard.name)
        return MeshTrailPersonMark.Known(MeshTrailContactNames.shown(owner, contacts), renamed)
    }

    /** The list in the order heard, each with its mark; unknown entries sharing a name are flagged. */
    fun list(heard: List<CompanionDirectResult.Heard>, contacts: List<MeshTrailContact>): List<MeshTrailNearbyPerson> {
        val marked = heard.map { it to mark(it, contacts) }
        val unknown = marked.filter { it.second == MeshTrailPersonMark.Unknown }.map { it.first }
        return marked.map { (person, mark) ->
            MeshTrailNearbyPerson(
                person, mark,
                mark == MeshTrailPersonMark.Unknown &&
                    unknown.any { it !== person && MeshTrailNameSkeleton.same(it.name, person.name) },
            )
        }
    }
}
