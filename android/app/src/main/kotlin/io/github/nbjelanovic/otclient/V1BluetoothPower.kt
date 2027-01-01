package io.github.nbjelanovic.otclient

import android.Manifest
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.provider.Settings
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay

/**
 * I-207: whether the phone's Bluetooth is on. True or false from Android; null when the phone has no
 * Bluetooth or Android would not say. Reading whether Bluetooth is on needs no permission.
 */
internal fun readBluetoothPower(context: Context): Boolean? = try {
    context.getSystemService(BluetoothManager::class.java)?.adapter?.isEnabled
} catch (_: SecurityException) {
    null
}

/** Follows Android's Bluetooth on/off broadcast while the screen is shown. */
@Composable
internal fun rememberBluetoothPower(): Boolean? {
    val context = LocalContext.current
    var power by remember(context) { mutableStateOf(readBluetoothPower(context)) }
    DisposableEffect(context) {
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                if (intent?.action != BluetoothAdapter.ACTION_STATE_CHANGED) return
                power = when (intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.ERROR)) {
                    BluetoothAdapter.STATE_ON -> true
                    BluetoothAdapter.STATE_OFF, BluetoothAdapter.STATE_TURNING_OFF, BluetoothAdapter.STATE_TURNING_ON -> false
                    else -> context?.let(::readBluetoothPower)
                }
            }
        }
        val filter = IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED)
        val registered = try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                // A protected framework broadcast; the Bluetooth module can have its own UID.
                context.registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED)
            } else {
                @Suppress("UnspecifiedRegisterReceiverFlag")
                context.registerReceiver(receiver, filter)
            }
            true
        } catch (_: RuntimeException) {
            false
        }
        // The state may have changed between the first read and registering.
        power = readBluetoothPower(context)
        onDispose { if (registered) runCatching { context.unregisterReceiver(receiver) } }
    }
    return power
}

/**
 * Android's own "Turn on Bluetooth?" prompt needs Nearby devices access on Android 12 and newer.
 * Without it, Bluetooth settings is the way to turn it on.
 */
internal fun bluetoothTurnOnIntent(context: Context): Intent {
    val canAsk = Build.VERSION.SDK_INT < Build.VERSION_CODES.S ||
        context.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED
    return if (canAsk) Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE) else Intent(Settings.ACTION_BLUETOOTH_SETTINGS)
}

/** I-207: one plain line across the top of every tab while Bluetooth is off. */
@Composable
internal fun V1BluetoothOffBanner(onTurnOn: () -> Unit) {
    Surface(color = MaterialTheme.colorScheme.errorContainer, modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.bluetooth_off_title), style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.onErrorContainer,
                modifier = Modifier.weight(1f).semantics { liveRegion = LiveRegionMode.Polite })
            TextButton(onClick = onTurnOn, colors = ButtonDefaults.textButtonColors(
                contentColor = MaterialTheme.colorScheme.onErrorContainer)) { Text(stringResource(R.string.bluetooth_off_turn_on)) }
        }
    }
}

/** I-207: the Device tab while Bluetooth is off, in place of setup or the connect card. */
@Composable
internal fun V1BluetoothOffPanel(onTurnOn: () -> Unit, onOpenSettings: () -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(stringResource(R.string.bluetooth_off_title), style = MaterialTheme.typography.titleLarge,
            modifier = Modifier.semantics { heading() })
        Text(stringResource(R.string.bluetooth_off_body))
        Button(onClick = onTurnOn, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.bluetooth_off_turn_on))
        }
        OutlinedButton(onClick = onOpenSettings, modifier = Modifier.fillMaxWidth()) {
            Text(stringResource(R.string.bluetooth_off_open_settings))
        }
    }
}

internal const val BACKGROUND_CONNECTION_SWITCH_TAG = "background-connection-switch"

/**
 * I-214: how long the switch may stay off after Android took the start. The service decides inside its own start
 * (a permission taken away in between, Android refusing the foreground promotion), and it does so at once.
 */
internal const val BACKGROUND_CONNECTION_START_WAIT_MILLIS = 3_000L

/**
 * I-208: background connection can be turned on or off whenever MeshTrail is connected.
 * [on] is what the connection owner reports, so the switch shows the real state.
 */
@Composable
internal fun V1BackgroundConnectionRow(on: Boolean, onChange: (Boolean) -> Boolean) {
    var failed by remember { mutableStateOf(false) }
    // I-214: a start Android took can still be refused inside the service. The switch then stayed off with no
    // word. Now it says so, and the choice is saved as Off again, as the switch shows.
    var waiting by remember { mutableStateOf(false) }
    LaunchedEffect(waiting, on) {
        if (on) {
            waiting = false
        } else if (waiting) {
            delay(BACKGROUND_CONNECTION_START_WAIT_MILLIS)
            waiting = false
            failed = true
            onChange(false)
        }
    }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.background_connection_title), style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.weight(1f))
            Switch(checked = on, onCheckedChange = { wanted ->
                val taken = onChange(wanted)
                failed = !taken && wanted
                waiting = taken && wanted
            },
                modifier = Modifier.testTag(BACKGROUND_CONNECTION_SWITCH_TAG))
        }
        Text(stringResource(if (on) R.string.background_connection_on else R.string.background_connection_off),
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (failed && !on) {
            Text(stringResource(R.string.background_connection_failed), color = MaterialTheme.colorScheme.error,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite })
        }
    }
}
