package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.RegionSelectionCatalog

/** Projects only this Ready session's verified setting; it neither reads nor retains authority. */
internal object V1SupportRegionProjector {
    fun from(state: TrailAppUiState): V1RadioRegion? {
        val runtime = (state as? TrailAppUiState.BluetoothDevice)?.runtimeState
        val configuration = (runtime as? BleRuntimeState.Ready)?.session?.configuration ?: return null
        if (!configuration.available || !configuration.regionAvailable ||
            configuration.regionRevision?.let { it > 0uL } != true
        ) return null
        val selection = configuration.regionSelectionId?.let(RegionSelectionCatalog::find) ?: return null
        // D-220: every catalog region is represented.
        return V1RadioRegion.fromSelection(selection)
    }
}

/** I-250: what the problem report needs from the connected device beyond the status. */
internal object V1SupportDeviceProjector {
    private val notAvailable = checkNotNull(V1PublicDiagnosticLabel.create("Not available"))

    /** The firmware version (build id) the device reports, and whether it is a release or a development build. */
    fun firmware(state: TrailAppUiState): V1PublicDiagnosticLabel {
        val firmware = readings(state)?.firmware?.value ?: return notAvailable
        val build = if (firmware.releaseGeneration == 0L) "development build" else "release ${firmware.releaseGeneration}"
        return V1PublicDiagnosticLabel.create("${firmware.version} ($build)")
            ?: checkNotNull(V1PublicDiagnosticLabel.create("Reported but not shown ($build)"))
    }

    /** The device does not report its board model; say so plainly while connected. */
    fun device(state: TrailAppUiState): V1PublicDiagnosticLabel =
        if (ready(state) != null) checkNotNull(V1PublicDiagnosticLabel.create("Not reported by the device"))
        else notAvailable

    fun readings(state: TrailAppUiState) = ready(state)?.deviceParameters?.snapshot

    private fun ready(state: TrailAppUiState) =
        ((state as? TrailAppUiState.BluetoothDevice)?.runtimeState as? BleRuntimeState.Ready)?.session

    /**
     * Help & support reads the device name and then the radio region once, the way Settings does, so the
     * report can name the region. Null: nothing to read (already known, busy, unsupported, or asked).
     */
    fun nextRead(configuration: BleConfigurationState?, askedName: Boolean, askedRegion: Boolean): V1OnboardingCommand? {
        if (configuration == null || !configuration.available || configuration.busy || !configuration.regionAvailable ||
            configuration.regionRevision != null) return null
        if (!V1OnboardingProjection.nameVerified(configuration)) {
            return if (configuration.nameRevision == null && !askedName) V1OnboardingCommand.ReadName else null
        }
        return if (askedRegion) null else V1OnboardingCommand.ReadRegion
    }
}
