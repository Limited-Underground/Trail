package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.CompanionCompatibilityReply
import io.github.nbjelanovic.otprotocol.CompanionCompatibilityRules
import io.github.nbjelanovic.otprotocol.CompanionCompatibilitySide
import io.github.nbjelanovic.otprotocol.CompanionCompatibilityStatus
import io.github.nbjelanovic.otprotocol.CompanionCompatibilityVerdict
import io.github.nbjelanovic.otprotocol.CompanionFeature

/**
 * D-352, D-353, D-354: what the version check found for this link. [features] are the ones both sides have; a feature
 * the device lacks is hidden ("Update your device to use this"). [deviceStep] is null for a device from before the
 * version check.
 */
data class V1DeviceCompatibility(
    val verdict: V1CompatibilityVerdict,
    val deviceStep: Int? = null,
    val features: ULong = CompanionFeature.ALL,
) {
    val updateNeeded: Boolean get() =
        verdict == V1CompatibilityVerdict.APP_UPDATE_NEEDED || verdict == V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED

    fun has(feature: CompanionFeature): Boolean = !updateNeeded && features and feature.mask != 0uL

    /** OT-0632: the board refused [feature]'s command as not supported; it is off for the rest of this connection. */
    fun without(feature: CompanionFeature): V1DeviceCompatibility = copy(features = features and feature.mask.inv())

    /**
     * I-158: only a device that said it has [CompanionFeature.GROUP_END_PROGRESS] is asked how far an end went;
     * a device without it refuses the read and the link drops.
     */
    val readsEndProgress: Boolean get() =
        verdict != V1CompatibilityVerdict.CHECKING && has(CompanionFeature.GROUP_END_PROGRESS)

    companion object {
        val CHECKING = V1DeviceCompatibility(V1CompatibilityVerdict.CHECKING)

        /**
         * TRANSITION (remove before the V1 release, D-353): no answer means a device from before the version check;
         * it is served as before, with every feature. The V1 release refuses it with "Update your device".
         */
        val OLDER_DEVICE = V1DeviceCompatibility(V1CompatibilityVerdict.OLDER_DEVICE,
            features = CompanionFeature.BEFORE_VERSION_CHECK)

        fun from(reply: CompanionCompatibilityReply?,
                 app: CompanionCompatibilitySide = V1ServerDirect.appSide): V1DeviceCompatibility {
            reply ?: return OLDER_DEVICE
            // The app decides by the steps; the device's own status only adds what it found.
            val verdict = when {
                reply.status == CompanionCompatibilityStatus.APP_UPDATE_NEEDED -> V1CompatibilityVerdict.APP_UPDATE_NEEDED
                else -> when (CompanionCompatibilityRules.verdict(app, reply.deviceStep, reply.oldestAppStep)) {
                    CompanionCompatibilityVerdict.APP_UPDATE_NEEDED -> V1CompatibilityVerdict.APP_UPDATE_NEEDED
                    CompanionCompatibilityVerdict.DEVICE_UPDATE_NEEDED -> V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED
                    CompanionCompatibilityVerdict.COMPATIBLE ->
                        if (reply.status == CompanionCompatibilityStatus.DEVICE_UPDATE_NEEDED) V1CompatibilityVerdict.DEVICE_UPDATE_NEEDED
                        else V1CompatibilityVerdict.COMPATIBLE
                }
            }
            return V1DeviceCompatibility(verdict, reply.deviceStep, CompanionCompatibilityRules.shared(app, reply.deviceFeatures))
        }
    }
}

enum class V1CompatibilityVerdict { CHECKING, COMPATIBLE, OLDER_DEVICE, APP_UPDATE_NEEDED, DEVICE_UPDATE_NEEDED }
