package io.github.nbjelanovic.otprotocol

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class MeshTrailPeopleTest {
    private fun hex(s: String) = s.chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private val rows: List<List<String>> by lazy {
        val stream = assertNotNull(javaClass.getResourceAsStream("/discovery_v1.tsv"))
        stream.bufferedReader().readLines().filter { it.isNotBlank() && !it.startsWith("#") }.map { it.split('\t') }
    }

    @Test
    fun replyTokensMatchTheSharedVectors() {
        val tokens = rows.filter { it[0] == "token" }
        assertTrue(tokens.size >= 12)
        for (row in tokens) {
            val (key, probe, salt, token) = listOf(hex(row[1]), hex(row[2]), hex(row[3]), hex(row[4]))
            assertContentEquals(token, MeshTrailReplyToken.of(key, probe, salt), row.joinToString())
            assertTrue(MeshTrailReplyToken.matches(key, probe, salt, token))
            val other = key.copyOf().also { it[31] = (it[31].toInt() xor 1).toByte() }
            assertFalse(MeshTrailReplyToken.matches(other, probe, salt, token))
            assertFalse(MeshTrailReplyToken.matches(key, probe, salt, token.copyOf(9)))
        }
        assertNull(MeshTrailReplyToken.of(ByteArray(31), ByteArray(4), ByteArray(8)))
        assertNull(MeshTrailReplyToken.of(ByteArray(32), ByteArray(3), ByteArray(8)))
    }

    @Test
    fun namesFollowTheBoardRules() {
        val names = rows.filter { it[0] == "name" }
        assertTrue(names.size >= 20)
        for (row in names) {
            assertEquals(row[2] == "1", MeshTrailPublicName.valid(hex(row[1])), row.joinToString())
        }
        assertTrue(MeshTrailPublicName.valid("Ana"))
        assertFalse(MeshTrailPublicName.valid("A\u200Bna"))
        assertFalse(MeshTrailPublicName.valid("Ana", max = 2))
        assertFalse(MeshTrailPublicName.valid("Anica Petrovi", max = MeshTrailPublicName.REQUEST_BYTES - 1))
    }

    @Test
    fun skeletonsCatchLookalikeNames() {
        assertEquals(MeshTrailNameSkeleton.of("Ana"), MeshTrailNameSkeleton.of("\u0410na"))  // Cyrillic A
        assertTrue(MeshTrailNameSkeleton.same("Ana", "\u0430n\u0430"))  // Cyrillic a twice
        assertTrue(MeshTrailNameSkeleton.same("Ana", "ANA"))
        assertTrue(MeshTrailNameSkeleton.same("Ana", "\uFF21na"))  // fullwidth A (NFKC)
        assertTrue(MeshTrailNameSkeleton.same("Paul", "PauI"))  // capital I looks like l
        assertTrue(MeshTrailNameSkeleton.same("Ali", "ALI") && MeshTrailNameSkeleton.same("ALI", "Ali"))
        assertTrue(MeshTrailNameSkeleton.same("Bob", "B\u043Eb"))  // Cyrillic o
        assertTrue(MeshTrailNameSkeleton.same("Strasse", "Stra\u00DFe"))
        assertFalse(MeshTrailNameSkeleton.same("Ana", "Ane"))
        assertFalse(MeshTrailNameSkeleton.same("Ana", "Anna"))
        assertNotEquals(MeshTrailNameSkeleton.of("Zo\u00EB"), MeshTrailNameSkeleton.of("Zoe x"))
    }

    @Test
    fun spacesAndInvisibleCharactersNeverMakeANameDifferent() {
        val same = listOf(
            "Ana\u00A0",            // no-break space at the end
            "\u3000Ana",            // ideographic space
            " Ana ",
            "A\u200Bna",            // zero-width space
            "A\u200Dna",            // zero-width joiner
            "\u200FAna\u200E",  // bidi marks
            "\u202EAna\u202C",  // bidi override
            "A\u00ADna",            // soft hyphen
            "\u0410n\u0430",  // mixed scripts: Cyrillic A, Latin n, Cyrillic a
        )
        for (name in same) assertTrue(MeshTrailNameSkeleton.same("Ana", name), name)
        assertTrue(MeshTrailNameSkeleton.same("Ana Kovac", "Ana  Kovac"))            // double space
        assertTrue(MeshTrailNameSkeleton.same("Ana Kovac", "Ana\u00A0\u3000Kovac"))
        assertTrue(MeshTrailNameSkeleton.same("Zo\u00EB", "Zoe\u0308"))           // composed and combining
        assertTrue(MeshTrailNameSkeleton.same("\u00C1na", "A\u0301na"))
        assertFalse(MeshTrailNameSkeleton.same("Ana Kovac", "AnaKovac"))              // a space still counts
        assertFalse(MeshTrailNameSkeleton.same("Ana", "\u00C1na"))                   // an accent still counts
        // Nothing left after cleaning compares the same as nothing else.
        assertFalse(MeshTrailNameSkeleton.same("", ""))
        assertFalse(MeshTrailNameSkeleton.same("\u200B", ""))
        assertFalse(MeshTrailNameSkeleton.same("\u200B", "\u200C"))
    }

    @Test
    fun aKnownDeviceUsingAnotherContactsNameIsWarnedAbout() {
        val ana = MeshTrailContact(key(1), "Ana", 1, verified = true, MeshTrailContactSource.QR)
        val marko = MeshTrailContact(key(40), "Marko", 2, verified = false, MeshTrailContactSource.NEARBY)
        val unnamed = MeshTrailContact(key(70), "", 3, verified = false, MeshTrailContactSource.CODE)
        val contacts = listOf(ana, marko, unnamed)
        // Marko's own device renamed itself "Ana": the warning, not Known.
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heardFrom(key(40), "ANA", 0, 1), contacts))
        // Marko's device under a new name of its own: Known, renamed.
        assertEquals(MeshTrailPersonMark.Known("Marko", renamed = true),
            MeshTrailPeopleNearby.mark(heardFrom(key(40), "Mare", 0, 2), contacts))
        assertEquals(MeshTrailPersonMark.Known("Marko"), MeshTrailPeopleNearby.mark(heardFrom(key(40), "MARKO ", 0, 3), contacts))
        assertEquals(MeshTrailPersonMark.Verified("Ana", renamed = true),
            MeshTrailPeopleNearby.mark(heardFrom(key(1), "Ana K", 0, 4), contacts))
        // Two contacts with the same name: each genuine device is shown as itself, never as a lookalike.
        val ana2 = MeshTrailContact(key(80), "ANA", 4, verified = false, MeshTrailContactSource.NEARBY)
        val twoAnas = listOf(ana, ana2, marko)
        assertEquals(MeshTrailPersonMark.Verified("Ana"), MeshTrailPeopleNearby.mark(heardFrom(key(1), "Ana", 0, 7), twoAnas))
        assertEquals(MeshTrailPersonMark.Known("ANA"), MeshTrailPeopleNearby.mark(heardFrom(key(80), "Ana", 0, 8), twoAnas))
        // ... while a third device as "Ana", or Marko's device taking that name, is warned about.
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heardFrom(key(81), "Ana", 0, 9), twoAnas))
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(heardFrom(key(40), "Ana", 0, 10), twoAnas))
        // A contact without a name is matched by key only; its name never warns.
        assertEquals(MeshTrailPersonMark.Known(""), MeshTrailPeopleNearby.mark(heardFrom(key(70), "Zed", 0, 5), contacts))
        assertEquals(MeshTrailPersonMark.Unknown, MeshTrailPeopleNearby.mark(heardFrom(key(71), "Zed", 0, 6), contacts))
    }

    private fun key(seed: Int) = ByteArray(32) { (seed + it).toByte() }

    private fun heardFrom(key: ByteArray, name: String, index: Int, saltByte: Int): CompanionDirectResult.Heard {
        val probe = byteArrayOf(1, 2, 3, 4)
        val salt = ByteArray(8) { (saltByte + it).toByte() }
        return CompanionDirectResult.Heard(index, 0, probe, salt, assertNotNull(MeshTrailReplyToken.of(key, probe, salt)), name)
    }

    @Test
    fun theListMarksContactsByKeyAndWarnsOnLookalikes() {
        val ana = MeshTrailContact(key(1), "Ana", 1000, verified = true, MeshTrailContactSource.QR)
        val marko = MeshTrailContact(key(40), "Marko", 2000, verified = false, MeshTrailContactSource.NEARBY)
        val contacts = listOf(ana, marko)
        val heard = listOf(
            heardFrom(key(1), "Ana", 0, 0x10),          // Ana's board: Verified
            heardFrom(key(40), "M", 1, 0x20),            // Marko's board under another name: Known, renamed
            heardFrom(key(90), "\u0410na", 2, 0x30),     // someone else as "Ana" (Cyrillic): lookalike
            heardFrom(key(91), "Jo", 3, 0x40),           // two unknown boards named Jo
            heardFrom(key(92), "JO", 4, 0x50),
            heardFrom(key(93), "Lea", 5, 0x60),
        )
        val list = MeshTrailPeopleNearby.list(heard, contacts)
        assertEquals(MeshTrailPersonMark.Verified("Ana"), list[0].mark)
        assertEquals(MeshTrailPersonMark.Known("Marko", renamed = true), list[1].mark)
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), list[2].mark)
        assertEquals(MeshTrailPersonMark.Unknown, list[3].mark)
        assertTrue(list[3].sharesName && list[4].sharesName)
        assertFalse(list[5].sharesName || list[0].sharesName || list[2].sharesName)
        // A forged reply carrying a contact's name and someone else's token is never marked Known.
        val forged = heardFrom(key(94), "Marko", 6, 0x70)
        assertEquals(MeshTrailPersonMark.Lookalike("Marko"), MeshTrailPeopleNearby.mark(forged, contacts))
        // A copied token with another salt does not match.
        val copied = CompanionDirectResult.Heard(7, 0, heard[0].probe, ByteArray(8), heard[0].token, "Ana")
        assertEquals(MeshTrailPersonMark.Lookalike("Ana"), MeshTrailPeopleNearby.mark(copied, contacts))
        assertEquals(MeshTrailPersonMark.Unknown, MeshTrailPeopleNearby.mark(heard[5], emptyList()))
    }

    @Test
    fun contactsKeepTheirKeyPrivate() {
        val k = key(5)
        val contact = MeshTrailContact(k, "Ana", 1, false, MeshTrailContactSource.NEARBY)
        k[0] = 99
        assertFalse(contact.sameKey(k))
        assertTrue(contact.sameKey(key(5)))
        contact.key[0] = 77
        assertTrue(contact.sameKey(key(5)))
        assertFalse(contact.toString().contains("Ana"))
        assertEquals(MeshTrailDeviceId.of(key(5)), contact.deviceId)
        assertTrue(contact.copy(verified = true).verified)
    }
}
