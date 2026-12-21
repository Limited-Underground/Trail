package io.github.nbjelanovic.otclient

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Where people are (D-221 Q-6b): a list, not a map. Distance and direction are worked out on the
 * phone from its own GPS (D-155); no coordinates are shown.
 */
internal object V1GroupLocationRules {
    private const val EARTH_RADIUS_M = 6_371_000.0
    private const val NEARBY_M = 20.0
    private val directions = listOf(
        "north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest",
    )

    fun distanceMeters(fromLat: Double, fromLon: Double, toLat: Double, toLon: Double): Double {
        val dLat = Math.toRadians(toLat - fromLat)
        val dLon = Math.toRadians(toLon - fromLon)
        val a = sin(dLat / 2) * sin(dLat / 2) +
            cos(Math.toRadians(fromLat)) * cos(Math.toRadians(toLat)) * sin(dLon / 2) * sin(dLon / 2)
        return 2 * EARTH_RADIUS_M * atan2(sqrt(a), sqrt(1 - a))
    }

    /** Compass bearing from the first point to the second, 0..360 degrees. */
    fun bearingDegrees(fromLat: Double, fromLon: Double, toLat: Double, toLon: Double): Double {
        val f1 = Math.toRadians(fromLat)
        val f2 = Math.toRadians(toLat)
        val dLon = Math.toRadians(toLon - fromLon)
        val y = sin(dLon) * cos(f2)
        val x = cos(f1) * sin(f2) - sin(f1) * cos(f2) * cos(dLon)
        return (Math.toDegrees(atan2(y, x)) + 360.0) % 360.0
    }

    fun direction(bearing: Double): String = directions[((bearing + 22.5) / 45.0).toInt() % 8]

    fun distanceText(meters: Double): String = when {
        meters < 1_000 -> "${((meters / 10).roundToInt() * 10).coerceAtLeast(10)} m"
        meters < 10_000 -> "%.1f km".format(java.util.Locale.ROOT, meters / 1_000)
        else -> "${(meters / 1_000).roundToLong()} km"
    }

    /** "1.2 km northeast", or "Within 20 m" when the two points are too close for a direction. */
    fun fromYou(phone: V1PhonePosition, coordinate: GroupLocationCoordinate): String {
        val lat = coordinate.latitudeDegrees()
        val lon = coordinate.longitudeDegrees()
        val meters = distanceMeters(phone.latitude, phone.longitude, lat, lon)
        if (meters < NEARBY_M) return "Within 20 m"
        return distanceText(meters) + " " + direction(bearingDegrees(phone.latitude, phone.longitude, lat, lon))
    }

    fun ageText(seconds: Long): String = when {
        seconds < 60 -> "just now"
        seconds < 3_600 -> "${seconds / 60} min ago"
        seconds < 86_400 -> "${seconds / 3_600} h ago"
        else -> "${seconds / 86_400} d ago"
    }

    /** One line per member: where they are from you and how old the reading is. */
    fun line(position: GroupLocationPosition, phone: V1PhonePosition?): String {
        val coordinate = position.coordinate
        val age = position.ageSeconds
        if (position.state == GroupPositionState.UNAVAILABLE || coordinate == null || age == null) {
            return "Location not shared"
        }
        val ago = ageText(age)
        return if (phone == null) "Location received $ago" else fromYou(phone, coordinate) + " · " + ago
    }
}

@Composable
internal fun V1GroupWhereSection(snapshot: GroupLocationSnapshot) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            V1GroupWhereContent(snapshot, "Nobody in your groups has shared a location yet.")
        }
    }
}

/**
 * Visual Batch 2 item 2.7: "Where people are" inside a card of the caller's, so a group's Location tab can show it
 * under its own sharing controls. [emptyText] when nobody has shared a location.
 */
@Composable
internal fun V1GroupWhereContent(snapshot: GroupLocationSnapshot?, emptyText: String) {
    val peers = snapshot?.peers.orEmpty()
    val located = peers.any { it.position.coordinate != null }
    val gps = rememberV1PhoneGps(active = located)
    // D-350: an arrow toward each person; the compass listens only while a direction can be shown on this screen.
    val heading = rememberV1Heading(active = located && gps.position != null, where = gps.position)
    Text("Where people are", style = MaterialTheme.typography.titleMedium,
        modifier = Modifier.semantics { heading() })
    if (peers.isEmpty()) {
        Text(emptyText)
        return
    }
    if (located && gps.position != null) V1HeadingReadout(heading)
    peers.forEach { peer ->
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Column(Modifier.weight(1f).semantics(mergeDescendants = true) {}) {
                Text(peer.displayAlias.value, style = MaterialTheme.typography.titleSmall)
                if (peer.administrator && peer.displayAlias.value != "Administrator") {
                    Text("Administrator", style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                Text(V1GroupLocationRules.line(peer.position, gps.position))
            }
            V1PersonCompass(heading, gps.position, peer.position.coordinate, peer.displayAlias.value)
        }
    }
    if (located) when (gps.state) {
        V1PhoneGpsState.ALLOW -> {
            Text("Allow phone location to see how far away people are and in which direction.")
            OutlinedButton(onClick = gps.askPermission) { Text("Allow phone location") }
        }
        V1PhoneGpsState.TURN_ON -> {
            Text("Turn on phone location to see how far away people are and in which direction.")
            OutlinedButton(onClick = gps.openSettings) { Text("Turn on phone location") }
        }
        V1PhoneGpsState.WAITING -> Text("Waiting for phone GPS to show distance and direction.")
        V1PhoneGpsState.OFF, V1PhoneGpsState.READY -> Unit
    }
}
