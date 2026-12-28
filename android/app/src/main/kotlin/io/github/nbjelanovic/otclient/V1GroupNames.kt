package io.github.nbjelanovic.otclient

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalContext
import org.json.JSONArray

/**
 * Group names typed at Create (D-221 Q-4). The device keeps no group name yet (D-229), so this
 * phone keeps the name for each group it created or joined, and the invitation carries it to the
 * person joining. Kept are the name, whether this phone's device created the group, and the members as last read.
 */
internal object V1GroupNameRules {
    const val MAX_CHARS = 40
    /** The invitation label limit on the device link, in UTF-8 bytes. */
    const val MAX_BYTES = 47
    const val FALLBACK = "MeshTrail group"

    /** What the name box accepts while typing: no control characters, at most 40 characters. */
    fun limit(input: String): String {
        val text = input.filterNot { it.isISOControl() }
        return if (text.codePointCount(0, text.length) <= MAX_CHARS) text
        else text.substring(0, text.offsetByCodePoints(0, MAX_CHARS))
    }

    /** The name to keep and send, or null when it can't be used as an invitation label. */
    fun clean(input: String): String? {
        val text = input.trim()
        return text.takeIf {
            it.isNotEmpty() && it.none(Char::isISOControl) && it.codePointCount(0, it.length) <= MAX_CHARS &&
                it.encodeToByteArray().size <= MAX_BYTES
        }
    }

    fun tooLong(input: String) = input.trim().encodeToByteArray().size > MAX_BYTES

    /**
     * I-505: the name a group shows under: its own signed name from the roster first (the same on every member's
     * phone, whoever made the group), then the name this phone kept, then the default.
     */
    fun shown(group: V1BoardGroupSummary?, groupId: ULong, store: V1GroupNameStore): String =
        group?.name?.let(::clean) ?: store.name(groupId) ?: FALLBACK

    /**
     * I-501: whether this phone's device administers the group: this phone's own record, else (app data cleared, a new
     * phone) what the device said. Null while neither knows.
     */
    fun administrator(groupId: ULong, store: V1GroupNameStore, groups: V1BoardGroupState): Boolean? =
        store.administrator(groupId) ?: groups.administers[groupId]
}

internal interface V1GroupNameStore {
    fun name(groupId: ULong): String?
    /** True when this phone's device created the group, false when it joined, null when unknown. */
    fun administrator(groupId: ULong): Boolean?
    fun save(groupId: ULong, name: String, administrator: Boolean): Boolean
    /**
     * I-583: the group's own name, as the device listed it. Until then the phone only had the invitation's label, which
     * may be the name of the device that sent it, and an old chat went back to that once the group was gone.
     */
    fun keepName(groupId: ULong, name: String) {}
    /** I-542: the members as the device last listed them, to name senders while it is not connected. */
    fun members(groupId: ULong): List<V1BoardGroupMember> = emptyList()
    /** An empty list forgets them (the group was cleared). */
    fun keepMembers(groupId: ULong, members: List<V1BoardGroupMember>) {}
}

internal class AndroidV1GroupNames(context: Context) : V1GroupNameStore {
    private val preferences = context.applicationContext.getSharedPreferences("v1-group-names", Context.MODE_PRIVATE)

    override fun name(groupId: ULong): String? =
        V1GroupNameRules.clean(preferences.getString("name-" + key(groupId), null).orEmpty())

    override fun administrator(groupId: ULong): Boolean? {
        val role = "admin-" + key(groupId)
        return if (preferences.contains(role)) preferences.getBoolean(role, false) else null
    }

    override fun save(groupId: ULong, name: String, administrator: Boolean): Boolean {
        val clean = V1GroupNameRules.clean(name) ?: return false
        return named(groupId, clean).putBoolean("admin-" + key(groupId), administrator).commit()
    }

    override fun keepName(groupId: ULong, name: String) {
        val clean = V1GroupNameRules.clean(name) ?: return
        if (clean != this.name(groupId)) named(groupId, clean).apply()
    }

    private fun named(groupId: ULong, clean: String) = preferences.edit().putString("name-" + key(groupId), clean)

    override fun members(groupId: ULong): List<V1BoardGroupMember> = runCatching {
        val rows = JSONArray(preferences.getString("members-" + key(groupId), null) ?: return emptyList())
        List(rows.length()) { index ->
            val row = rows.getJSONArray(index)
            V1BoardGroupMember(row.getString(2), administrator = row.getBoolean(1), senderTag = row.getString(0))
        }
    }.getOrDefault(emptyList())

    override fun keepMembers(groupId: ULong, members: List<V1BoardGroupMember>) {
        val value = if (members.isEmpty()) null else JSONArray(members.map {
            JSONArray(listOf(it.senderTag, it.administrator, it.alias))
        }).toString()
        if (value != preferences.getString("members-" + key(groupId), null)) {
            preferences.edit().putString("members-" + key(groupId), value).apply()
        }
    }

    private fun key(groupId: ULong) = groupId.toString(16)
}

/** Tests and previews supply their own store. */
internal val LocalV1GroupNames = staticCompositionLocalOf<V1GroupNameStore?> { null }

@Composable
internal fun rememberV1GroupNames(): V1GroupNameStore {
    LocalV1GroupNames.current?.let { return it }
    val context = LocalContext.current
    return remember(context) { AndroidV1GroupNames(context) }
}
