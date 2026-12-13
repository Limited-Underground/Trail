package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionDirectBinding
import io.github.nbjelanovic.otprotocol.MeshTrailContact

/** I-336, I-337: nicknames and mutes in memory, for host tests. */
internal class MemoryV1ContactPrefs : V1ContactPrefs {
    val nicknames = HashMap<String, String>()
    val mutes = HashSet<String>()

    override fun nickname(peer: ByteArray) = nicknames[V1ContactPrefsRules.peerKey(peer)]

    override fun setNickname(peer: ByteArray, name: String?): Boolean {
        val clean = V1ContactPrefsRules.clean(name)
        if (clean == null && !name.isNullOrBlank()) return false
        if (clean == null) nicknames.remove(V1ContactPrefsRules.peerKey(peer)) else nicknames[V1ContactPrefsRules.peerKey(peer)] = clean
        V1ContactsRevision.bump()
        return true
    }

    override fun muted(chat: CompanionDirectBinding) = V1ContactPrefsRules.chatKey(chat) in mutes

    override fun setMuted(chat: CompanionDirectBinding, muted: Boolean): Boolean {
        if (muted) mutes += V1ContactPrefsRules.chatKey(chat) else mutes -= V1ContactPrefsRules.chatKey(chat)
        V1ContactsRevision.bump()
        return true
    }

    override fun forget(peer: ByteArray): Boolean {
        val device = V1ContactPrefsRules.peerKey(peer)
        nicknames.remove(device)
        mutes.removeAll { it.startsWith("$device-") }
        V1ContactsRevision.bump()
        return true
    }
}

/** The contact memory without a file, for host tests. */
internal class MemoryV1ContactBook(initial: List<MeshTrailContact> = emptyList()) : V1ContactBook {
    val memory = V1ContactMemory { 1_000L }.also { memory ->
        memory.attach(object : V1ContactStorage {
            override fun read() = V1ContactLoad.Loaded(initial)
            override fun write(contacts: List<MeshTrailContact>) = true
            override fun keep() = true
        })
    }

    override fun contacts(): List<MeshTrailContact> = memory.all()

    override fun remove(peer: ByteArray): Boolean = memory.remove(peer).also { if (it) V1ContactsRevision.bump() }
}
