package io.github.nbjelanovic.otclient

enum class V1AppDestination { MESSAGES, GROUP, DEVICE }

enum class V1AppNavigationLayout { BOTTOM_BAR, NAVIGATION_RAIL }

sealed interface V1MessageDraftRoute {
    data class Group(val groupToken: V1GroupToken) : V1MessageDraftRoute
    data class Direct(val peerToken: V1DirectPeerToken) : V1MessageDraftRoute
    /** Task 3: the conversation with the paired device. */
    data object PairedDevice : V1MessageDraftRoute
}

class V1AppNavigationState private constructor(
    val selectedDestination: V1AppDestination,
    drafts: Map<V1MessageDraftRoute, String>,
) {
    private val drafts = drafts.toMap()

    fun select(destination: V1AppDestination): V1AppNavigationState =
        V1AppNavigationState(destination, drafts)

    fun draftFor(route: V1MessageDraftRoute): String = drafts[route].orEmpty()

    fun updateDraft(route: V1MessageDraftRoute, value: String): V1AppNavigationState? {
        if (value.length > V1_NAVIGATION_DRAFT_MAX_CHARS) return null
        if (value.any { it.isISOControl() && it != '\n' && it != '\t' }) return null
        val updated = if (value.isEmpty()) drafts - route else drafts + (route to value)
        return V1AppNavigationState(selectedDestination, updated)
    }

    override fun toString(): String =
        "V1AppNavigationState(selectedDestination=$selectedDestination, draftCount=${drafts.size}, drafts=redacted)"

    companion object {
        fun empty(): V1AppNavigationState = V1AppNavigationState(V1AppDestination.MESSAGES, emptyMap())

        /**
         * Keeps the paired-device draft across a rotation (D-219). Group and direct drafts join when
         * those conversations exist (tasks 5 and 6); their tokens are not written to saved state yet.
         */
        internal val draftSaver: androidx.compose.runtime.saveable.Saver<V1AppNavigationState, String> =
            androidx.compose.runtime.saveable.Saver(
                save = { it.draftFor(V1MessageDraftRoute.PairedDevice) },
                restore = { empty().updateDraft(V1MessageDraftRoute.PairedDevice, it) ?: empty() },
            )
    }
}

internal const val V1_NAVIGATION_DRAFT_MAX_CHARS = 500
