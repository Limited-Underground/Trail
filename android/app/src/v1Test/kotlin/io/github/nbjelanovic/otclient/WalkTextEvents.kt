package io.github.nbjelanovic.otclient

import android.content.Context

/** V1-Test only logs how a text goes; no other app is told. */
@Suppress("UnusedReceiverParameter")
internal fun Context.textEventListener(): ((V1TextEvent, Boolean, Int, Long) -> Unit)? = null
