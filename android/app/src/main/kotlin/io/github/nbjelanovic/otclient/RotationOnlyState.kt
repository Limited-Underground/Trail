package io.github.nbjelanovic.otclient

import androidx.activity.compose.LocalActivity
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.currentCompositeKeyHashCode
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.ViewModelStoreOwner

/**
 * D-219: one-time codes the person is typing (a pairing code, a group invite code) survive a
 * rotation without entering Android's saved-state bundle, which can outlive the app process.
 * A value is handed over only while the Activity is rebuilt for a configuration change; leaving the
 * screen any other way forgets it. A handed-over value stays in memory at most until the Activity
 * closes. Nothing survives the app process or reaches storage.
 */
internal class RotationOnlyValues : ViewModel() {
    private class Held(val value: Any?)

    private val held = HashMap<String, Held>()

    fun hold(key: String, value: Any?) {
        held[key] = Held(value)
    }

    /** Returns false when nothing was held, so a held null is still restored. */
    fun take(key: String, restore: (Any?) -> Unit): Boolean {
        val value = held.remove(key) ?: return false
        restore(value.value)
        return true
    }

    override fun onCleared() {
        held.clear()
    }
}

/**
 * Like `remember`, but the value also survives a rotation, in memory only. Without an Activity
 * (some tests) it behaves exactly like `remember`.
 */
@Composable
internal fun <T> rememberAcrossRotation(initial: () -> T): MutableState<T> {
    val activity = LocalActivity.current
    val store = remember(activity) {
        (activity as? ViewModelStoreOwner)?.let { ViewModelProvider(it)[RotationOnlyValues::class.java] }
    }
    // The same position in the screen gives the same key after the Activity is rebuilt.
    val key = "rotation-only:" + currentCompositeKeyHashCode.toString(36)
    val state = remember {
        var restored: MutableState<T>? = null
        @Suppress("UNCHECKED_CAST")
        store?.take(key) { restored = mutableStateOf(it as T) }
        restored ?: mutableStateOf(initial())
    }
    DisposableEffect(store, key) {
        onDispose {
            if (store != null && activity?.isChangingConfigurations == true) store.hold(key, state.value)
        }
    }
    return state
}
