package io.github.nbjelanovic.otclient

import android.content.Context

/**
 * OT-0664: how each text goes, for range tests. Only test builds have one ([openTextTrace] gives none in a release).
 * It is told that a text was sent or came, and sees the texts still under way after each change; it never keeps or
 * passes on a text, a name or an ID.
 */
internal interface V1TextTrace {
    /** A text of a chat outside a group was taken for sending, with this phone's own id for it. */
    fun directSent(id: UInt)
    /** After each change: every text of the chats outside a group. */
    fun directNow(texts: Sequence<V1DirectMessage>)
    /** A group text was taken for sending. Its running number, for [groupAccepted] or [groupNotSent]. */
    fun groupSent(): Int
    /** The device took it and gave it [number] in [groupId]. */
    fun groupAccepted(sent: Int, groupId: ULong, number: UInt)
    /** It was not sent, or the device never confirmed it. */
    fun groupNotSent(sent: Int)
    /** After each change: every group text. */
    fun groupNow(texts: List<V1GroupChatMessage>)
    /** A text of someone else's came, for the first time. */
    fun received(group: Boolean)
}

/** Chats never fail over the trace. */
internal inline fun V1TextTrace?.tell(step: V1TextTrace.() -> Unit) {
    if (this != null) runCatching { step() }
}

/** Gives both stores this process's trace, or none in a release. */
internal fun attachTextTrace(context: Context, log: (String) -> Unit) {
    val trace = context.openTextTrace(log)
    V1DirectChatStore.process.model.trace = trace
    V1GroupChatStore.process.trace = trace
}
