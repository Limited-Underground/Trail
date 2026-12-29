package io.github.nbjelanovic.otprotocol

/**
 * The V1 version check (D-352, D-353, D-354; docs/protocol/COMPATIBILITY.md). The app says its step, the oldest device
 * step it serves and its features (kind 0x0d); the device answers with its own (kind 0x91). All fields little-endian;
 * a receiver ignores bytes past those it knows.
 */
enum class CompanionFeature(val bit: Int) {
    GROUP_MESSAGES(0),
    GROUP_LOCATIONS(1),
    QR_INVITE_JOIN(2),
    MEMBER_LEAVE(3),
    END_FORGET_GROUP(4),
    DIRECT_MESSAGES_PAIRING(5),
    TIMED_LOCATION_SHARING(6),
    PUBLIC_PROFILE_NAME(7),
    REGION_CONFIGURATION(8),
    FACTORY_RESET(9),
    BOARD_GNSS(10),
    PEOPLE_NEARBY(11),
    START_CHAT_AGAIN(12),
    CONTACTS_ONLY_BLOCKED(13),
    REQUEST_LOCATION(14),
    /** I-158 (OT-0584): Group Delivery number 0 reads how far an ended group's end went. */
    GROUP_END_PROGRESS(15),
    /** D-377 part 3: Group Coming (operation 18) answers how many texts are still coming from each member. */
    GROUP_COMING(16),
    /** I-501: Group Admin (operation 19) answers whether this board is a group's administrator. */
    GROUP_ADMIN(17),
    /** D-398: groups nearby and request to join (group operations 20 to 28). No normal device build has it yet. */
    GROUPS_NEARBY(18),
    /** I-538: End chat keeps location sharing on (OTDC 30, 31 and the state "ended"). */
    LOCATION_AFTER_END(19),
    /** I-539: the two devices prove to each other that they know a chat's code. */
    CODE_PROOF(20),
    /**
     * D-426: private texts between a member and their group's server (group operations 29 to 33). Not in [ALL]: an app
     * says it only when it can show them, and the device then tells the server.
     */
    SERVER_DIRECT(21),
    /** I-563 (D-428): an urgent chat text goes before the texts the device holds (OTDC 32). */
    SEND_FIRST(22),
    ;

    val mask: ULong get() = 1uL shl bit

    companion object {
        /** Every feature a normal build of this app uses. */
        val ALL: ULong = entries.fold(0uL) { bits, feature -> bits or feature.mask } and SERVER_DIRECT.mask.inv()

        /**
         * What a device from before the version check serves: every feature up to bit 14. Later features need the
         * device to say so in its answer.
         */
        val BEFORE_VERSION_CHECK: ULong =
            ALL and GROUP_END_PROGRESS.mask.inv() and GROUP_COMING.mask.inv() and GROUP_ADMIN.mask.inv() and
                GROUPS_NEARBY.mask.inv() and LOCATION_AFTER_END.mask.inv() and CODE_PROOF.mask.inv() and SEND_FIRST.mask.inv()
    }
}

enum class CompanionCompatibilityStatus(val wire: Int) {
    OK(0),
    APP_UPDATE_NEEDED(1),
    DEVICE_UPDATE_NEEDED(2),
    ;

    companion object {
        fun fromWire(value: Int): CompanionCompatibilityStatus? = entries.firstOrNull { it.wire == value }
    }
}

/** What one side says about itself: its step, the oldest partner step it serves, and its features. */
data class CompanionCompatibilitySide(val step: Int, val oldestPartnerStep: Int, val features: ULong)

data class CompanionCompatibilityReply(
    val status: CompanionCompatibilityStatus,
    val deviceStep: Int,
    val oldestAppStep: Int,
    val deviceFeatures: ULong,
)

object CompanionCompatibilityCodec {
    const val REQUEST_KIND = 0x0d
    const val RESPONSE_KIND = 0x91
    const val HEADER_BYTES = 8
    const val REQUEST_BYTES = HEADER_BYTES + 12
    const val RESPONSE_BYTES = HEADER_BYTES + 13
    private val magic = byteArrayOf(0x4f, 0x54, 0x43, 0x56) // 'OTCV'
    private const val VERSION = 1

    /** This app (V1): step 1, serves devices from step 1, every feature a normal build uses. */
    const val APP_STEP = 1
    const val OLDEST_DEVICE_STEP = 1
    val APP = CompanionCompatibilitySide(APP_STEP, OLDEST_DEVICE_STEP, CompanionFeature.ALL)

    fun encodeRequest(app: CompanionCompatibilitySide = APP): ByteArray? {
        if (app.step !in 0..0xffff || app.oldestPartnerStep !in 0..0xffff) return null
        return header(REQUEST_BYTES).also {
            putLe(it, 8, app.step.toULong(), 2)
            putLe(it, 10, app.oldestPartnerStep.toULong(), 2)
            putLe(it, 12, app.features, 8)
        }
    }

    fun decodeRequest(payload: ByteArray): CompanionCompatibilitySide? {
        if (!validHeader(payload, REQUEST_BYTES)) return null
        return CompanionCompatibilitySide(getLe(payload, 8, 2).toInt(), getLe(payload, 10, 2).toInt(), getLe(payload, 12, 8))
    }

    fun encodeReply(reply: CompanionCompatibilityReply): ByteArray? {
        if (reply.deviceStep !in 0..0xffff || reply.oldestAppStep !in 0..0xffff) return null
        return header(RESPONSE_BYTES).also {
            it[8] = reply.status.wire.toByte()
            putLe(it, 9, reply.deviceStep.toULong(), 2)
            putLe(it, 11, reply.oldestAppStep.toULong(), 2)
            putLe(it, 13, reply.deviceFeatures, 8)
        }
    }

    fun decodeReply(payload: ByteArray): CompanionCompatibilityReply? {
        if (!validHeader(payload, RESPONSE_BYTES)) return null
        val status = CompanionCompatibilityStatus.fromWire(payload[8].toInt() and 0xff) ?: return null
        return CompanionCompatibilityReply(status, getLe(payload, 9, 2).toInt(), getLe(payload, 11, 2).toInt(), getLe(payload, 13, 8))
    }

    private fun header(size: Int) = ByteArray(size).also { magic.copyInto(it); it[4] = VERSION.toByte() }

    /**
     * The magic must match and the version byte is 1. Bytes 5..7 are ignored (I-485), so a later device may use them;
     * a longer payload is accepted.
     */
    private fun validHeader(payload: ByteArray, minimum: Int) = payload.size in minimum..CompanionConfigurationCodec.MAX_PAYLOAD_BYTES &&
        magic.indices.all { payload[it] == magic[it] } && payload[4].toInt() == VERSION

    private fun getLe(bytes: ByteArray, offset: Int, count: Int): ULong {
        var value = 0uL
        repeat(count) { value = value or ((bytes[offset + it].toInt() and 0xff).toULong() shl (8 * it)) }
        return value
    }

    private fun putLe(bytes: ByteArray, offset: Int, value: ULong, count: Int) {
        repeat(count) { bytes[offset + it] = (value shr (8 * it)).toByte() }
    }
}

/** What the app does with the two sides' steps (D-354). */
enum class CompanionCompatibilityVerdict { COMPATIBLE, APP_UPDATE_NEEDED, DEVICE_UPDATE_NEEDED }

object CompanionCompatibilityRules {
    fun verdict(app: CompanionCompatibilitySide, deviceStep: Int, oldestAppStep: Int): CompanionCompatibilityVerdict = when {
        app.step < oldestAppStep -> CompanionCompatibilityVerdict.APP_UPDATE_NEEDED
        deviceStep < app.oldestPartnerStep -> CompanionCompatibilityVerdict.DEVICE_UPDATE_NEEDED
        else -> CompanionCompatibilityVerdict.COMPATIBLE
    }

    fun shared(app: CompanionCompatibilitySide, deviceFeatures: ULong): ULong = app.features and deviceFeatures
}
