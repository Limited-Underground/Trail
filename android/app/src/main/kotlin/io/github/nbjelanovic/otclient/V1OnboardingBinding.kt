package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.RegionSelectionCatalog

/** Ephemeral callback fence. Never saved, logged, or used as device authorization. */
internal class V1OnboardingScope private constructor(
    private val endpoint: String,
    private val nonce: Long,
    private val configurationOwner: Long,
) {
    fun matches(session: BleActiveSession): Boolean = endpoint == session.companion.endpointToken &&
        nonce == session.sessionNonce && configurationOwner == session.configuration.editorSessionId
    override fun toString() = "V1OnboardingScope(redacted)"
    companion object {
        fun from(session: BleActiveSession) = V1OnboardingScope(
            session.companion.endpointToken, session.sessionNonce, session.configuration.editorSessionId,
        )
    }
}

/** Resume from this protected session's readbacks, never a cached step or local draft. */
internal object V1OnboardingProjection {
    fun nameVerified(configuration: BleConfigurationState): Boolean = configuration.available &&
        configuration.nameRevision != null && configuration.nameRevision != 0uL &&
        configuration.deviceName?.let(V1DeviceName::create) != null

    fun stage(runtime: BleRuntimeState?): V1SetupStage = when (runtime) {
        is BleRuntimeState.Ready -> {
            val configuration = runtime.session.configuration
            when {
                !nameVerified(configuration) ->
                    V1SetupStage.NAME_DEVICE
                !configuration.regionAvailable || configuration.regionRevision == null ||
                    configuration.regionRevision == 0uL ||
                    configuration.regionSelectionId?.let(RegionSelectionCatalog::find) == null ->
                    V1SetupStage.CONFIRM_RADIO_REGION
                !publicVerified(configuration) || configuration.busy -> V1SetupStage.PUBLIC_PROFILE
                else -> V1SetupStage.COMPLETE
            }
        }
        is BleRuntimeState.Connecting, is BleRuntimeState.Negotiating,
        is BleRuntimeState.AwaitingAuthorization, is BleRuntimeState.Reconnecting,
        BleRuntimeState.FindingReturningOwner -> V1SetupStage.SECURE_PAIR_AND_AUTHORIZE
        else -> V1SetupStage.MATCH_DEVICE
    }

    // Saved region selection is not compatible RF configuration or TX authority.
    val radioTransmissionAllowed: Boolean get() = false
    fun publicVerified(configuration: BleConfigurationState): Boolean = configuration.publicProfileAvailable &&
        configuration.publicRevision?.let { it>0uL }==true &&
        configuration.publicName?.let(V1PublicName::create)!=null &&
        configuration.publicName?.let(io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec::validName)==true &&
        configuration.publiclyDiscoverable!=null
    fun canComplete(runtime: BleRuntimeState?): Boolean = stage(runtime)==V1SetupStage.COMPLETE
}

/** D-423: the one name a person has: it must fit both places the device keeps it in. */
internal object V1PersonName {
    fun valid(value: String): Boolean = V1DeviceName.create(value) != null && V1PublicName.create(value) != null &&
        io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.validName(value)

    /** What Settings shows: the name others see; the device's own while there is no other. Null: not read yet. */
    fun shown(state: BleConfigurationState): String? = when {
        !state.publicProfileAvailable -> state.deviceName
        state.publicRevision == null -> null
        else -> state.publicName ?: state.deviceName
    }

    /** The device's own name when it differs from the name others see (saved before D-423, or only half saved). */
    fun differing(state: BleConfigurationState): String? = state.deviceName?.takeIf {
        state.nameRevision != null && state.publicRevision != null && state.publicName != null && it != state.publicName
    }
}

internal sealed interface V1OnboardingCommand {
    data object ReadName : V1OnboardingCommand
    data class WriteName(val value: String) : V1OnboardingCommand
    data object ReadRegion : V1OnboardingCommand
    data class WriteRegion(val selectionId: Int) : V1OnboardingCommand
    data object ReadPublicProfile : V1OnboardingCommand
    data class WritePublicProfile(val name: String, val visible: Boolean) : V1OnboardingCommand
    /** D-423: the person's one name, in both places; [visible] null keeps Discoverable as it is. */
    data class SaveName(val name: String, val visible: Boolean? = null) : V1OnboardingCommand
}

/** Validate at click time; a stale composable cannot mutate a replacement session. */
internal class V1OnboardingBinding(
    private val runtime: () -> BleRuntimeState?,
    private val send: (V1OnboardingCommand) -> Boolean,
) {
    fun submit(scope: V1OnboardingScope, command: V1OnboardingCommand, onboarding: Boolean = true): Boolean {
        val ready = runtime() as? BleRuntimeState.Ready ?: return false
        val state = ready.session.configuration
        if (!scope.matches(ready.session) || !state.available || state.saving != null) return false
        // I-558: a save waits while the app is busy with the device; a read is asked again by the screen.
        val read = command == V1OnboardingCommand.ReadName || command == V1OnboardingCommand.ReadRegion ||
            command == V1OnboardingCommand.ReadPublicProfile
        if (read && state.busy) return false
        val stage = V1OnboardingProjection.stage(ready)
        val permitted = when (command) {
            V1OnboardingCommand.ReadName -> !onboarding || stage == V1SetupStage.NAME_DEVICE
            is V1OnboardingCommand.WriteName -> (!onboarding || stage == V1SetupStage.NAME_DEVICE) &&
                state.nameRevision != null && state.nameRevision != ULong.MAX_VALUE &&
                V1DeviceName.create(command.value) != null
            V1OnboardingCommand.ReadRegion -> (!onboarding || stage == V1SetupStage.CONFIRM_RADIO_REGION) &&
                V1OnboardingProjection.nameVerified(state) && state.regionAvailable
            is V1OnboardingCommand.WriteRegion -> (!onboarding || stage == V1SetupStage.CONFIRM_RADIO_REGION) &&
                V1OnboardingProjection.nameVerified(state) &&
                state.regionAvailable && state.regionRevision != null && state.regionRevision != ULong.MAX_VALUE &&
                RegionSelectionCatalog.find(command.selectionId) != null
            V1OnboardingCommand.ReadPublicProfile -> stage in listOf(V1SetupStage.PUBLIC_PROFILE,V1SetupStage.COMPLETE) && state.publicProfileAvailable
            is V1OnboardingCommand.WritePublicProfile -> stage in listOf(V1SetupStage.PUBLIC_PROFILE,V1SetupStage.COMPLETE) && state.publicProfileAvailable &&
                state.publicRevision!=null && state.publicRevision!=ULong.MAX_VALUE &&
                V1PublicName.create(command.name)!=null &&
                io.github.nbjelanovic.otprotocol.CompanionPublicProfileCodec.validName(command.name)
            is V1OnboardingCommand.SaveName -> (!onboarding || stage == V1SetupStage.PUBLIC_PROFILE) &&
                V1PersonName.valid(command.name) && state.nameRevision != null && state.nameRevision != ULong.MAX_VALUE &&
                (!state.publicProfileAvailable || state.publicRevision != null && state.publicRevision != ULong.MAX_VALUE)
        }
        return permitted && send(command)
    }
}
