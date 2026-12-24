package io.github.nbjelanovic.otclient

import android.content.Context

/**
 * I-236: the chats outside a group contain private message text. Like the paired-device outbox
 * ([AndroidV1TextOutboxStorage]) they are saved outside Android backups, encrypted under an app key of their own.
 */
internal class AndroidV1DirectChatStorage(context: Context) : V1DirectChatStorage {
    private val file = AndroidV1SealedFile(context, "v1-direct-chats.bin", "v1-direct-chats", V1DirectChatSnapshotCodec.MAX_BYTES)

    /** No file is an empty snapshot; contents that don't decode are unreadable for good. */
    override fun load(): V1DirectChatLoad = when (val sealed = file.load()) {
        V1SealedLoad.Missing -> V1DirectChatLoad.Found(V1DirectChatSnapshot())
        V1SealedLoad.Unreadable -> V1DirectChatLoad.Unreadable
        V1SealedLoad.Failed -> V1DirectChatLoad.Failed
        is V1SealedLoad.Found -> try {
            V1DirectChatSnapshotCodec.decode(sealed.cleartext)?.let { V1DirectChatLoad.Found(it) } ?: V1DirectChatLoad.Unreadable
        } finally {
            sealed.cleartext.fill(0)
        }
    }

    override fun keepAside(): Boolean = file.keepAside()

    override fun save(snapshot: V1DirectChatSnapshot): Boolean =
        V1DirectChatSnapshotCodec.encode(snapshot)?.let(file::save) ?: false
}
