package io.github.nbjelanovic.otclient

import android.content.Context

/** The operation log's size in a release: two segments of events, and two half this size of board readings. */
internal const val OPERATION_LOG_SEGMENT_BYTES = 32 * 1024
internal const val OPERATION_LOG_ATTACHMENT_MAX_BYTES = 128 * 1024

/** A release tells nobody how a text goes. */
@Suppress("UnusedReceiverParameter", "UNUSED_PARAMETER")
internal fun Context.openTextTrace(log: (String) -> Unit): V1TextTrace? = null
