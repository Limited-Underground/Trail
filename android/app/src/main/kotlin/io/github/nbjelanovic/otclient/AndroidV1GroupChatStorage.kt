package io.github.nbjelanovic.otclient

import android.content.Context

/** I-504: the group conversations, kept as chats outside a group are ([AndroidV1DirectChatStorage]). */
internal class AndroidV1GroupChatStorage(context: Context) : V1GroupChatStorage {
    private val file = AndroidV1SealedFile(context, "v1-group-chats.bin", "v1-group-chats", V1GroupChatSnapshotCodec.MAX_BYTES)

    /** No file is an empty snapshot; contents that don't decode are unreadable for good. */
    override fun load(): V1GroupChatLoad = when (val sealed = file.load()) {
        V1SealedLoad.Missing -> V1GroupChatLoad.Found(V1GroupChatSnapshot())
        V1SealedLoad.Unreadable -> V1GroupChatLoad.Unreadable
        V1SealedLoad.Failed -> V1GroupChatLoad.Failed
        is V1SealedLoad.Found -> try {
            V1GroupChatSnapshotCodec.decode(sealed.cleartext)?.let { V1GroupChatLoad.Found(it) } ?: V1GroupChatLoad.Unreadable
        } finally {
            sealed.cleartext.fill(0)
        }
    }

    override fun keepAside(): Boolean = file.keepAside()

    override fun save(snapshot: V1GroupChatSnapshot): Boolean =
        V1GroupChatSnapshotCodec.encode(snapshot)?.let(file::save) ?: false
}
