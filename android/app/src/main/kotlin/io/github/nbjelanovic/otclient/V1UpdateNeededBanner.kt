package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.nbjelanovic.otprotocol.CompanionFeature

/**
 * D-354: the version check found this app or the device must be updated first. It stays across the top of the app;
 * messages and contacts stay readable, and nothing is sent until the update.
 */
/** The connected device's version check, for [V1FeatureGate]; null with no device connected. */
internal val LocalV1DeviceCompatibility = compositionLocalOf<V1DeviceCompatibility?> { null }

/**
 * I-440 (D-352): the device answered the version check and lacks [feature]. While it is checking, with no device, or
 * when an update is needed (the banner says so) nothing is hidden here.
 */
internal fun V1DeviceCompatibility?.lacks(feature: CompanionFeature): Boolean = this != null &&
    (verdict == V1CompatibilityVerdict.COMPATIBLE || verdict == V1CompatibilityVerdict.OLDER_DEVICE) &&
    features and feature.mask == 0uL

/** I-440 (D-352): [content] when the connected device has [feature]; otherwise "Update your device to use this". */
@Composable
internal fun V1FeatureGate(feature: CompanionFeature, content: @Composable () -> Unit) {
    if (LocalV1DeviceCompatibility.current.lacks(feature)) {
        Text(stringResource(R.string.version_update_device_to_use), style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    } else content()
}

@Composable
internal fun V1UpdateNeededBanner(compatibility: V1DeviceCompatibility?) {
    val (title, body) = when (compatibility?.verdict) {
        V1CompatibilityVerdict.APP_UPDATE_NEEDED -> R.string.version_update_app_title to R.string.version_update_app_body
        V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED -> R.string.version_update_device_title to R.string.version_update_device_body
        else -> return
    }
    Surface(color = MaterialTheme.colorScheme.errorContainer, contentColor = MaterialTheme.colorScheme.onErrorContainer,
        modifier = Modifier.fillMaxWidth().semantics { liveRegion = LiveRegionMode.Polite }) {
        Column(Modifier.padding(horizontal = 16.dp, vertical = 8.dp)) {
            Text(stringResource(title), style = MaterialTheme.typography.titleMedium)
            Text(stringResource(body), style = MaterialTheme.typography.bodyMedium)
        }
    }
}
