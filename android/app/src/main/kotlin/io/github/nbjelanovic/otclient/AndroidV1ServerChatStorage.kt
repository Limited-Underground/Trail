package io.github.nbjelanovic.otclient

import android.content.Context

/** D-426: the chats with group servers, kept as the group conversations are ([AndroidV1GroupChatStorage]). */
internal class AndroidV1ServerChatStorage(context: Context) : V1ServerChatStorage {
    private val file = AndroidV1SealedFile(context, "v1-server-chats.bin", "v1-server-chats", V1ServerChatSnapshotCodec.MAX_BYTES)

    /** No file is an empty snapshot; contents that don't decode are unreadable for good. */
    override fun load(): V1ServerChatLoad = when (val sealed = file.load()) {
        V1SealedLoad.Missing -> V1ServerChatLoad.Found(V1ServerChatSnapshot())
        V1SealedLoad.Unreadable -> V1ServerChatLoad.Unreadable
        V1SealedLoad.Failed -> V1ServerChatLoad.Failed
        is V1SealedLoad.Found -> try {
            V1ServerChatSnapshotCodec.decode(sealed.cleartext)?.let { V1ServerChatLoad.Found(it) } ?: V1ServerChatLoad.Unreadable
        } finally {
            sealed.cleartext.fill(0)
        }
    }

    override fun keepAside(): Boolean = file.keepAside()

    override fun save(snapshot: V1ServerChatSnapshot): Boolean =
        V1ServerChatSnapshotCodec.encode(snapshot)?.let(file::save) ?: false
}
