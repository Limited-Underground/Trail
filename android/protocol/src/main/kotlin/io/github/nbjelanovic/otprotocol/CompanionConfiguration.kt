package io.github.nbjelanovic.otprotocol

/** Strict negotiated configuration profiles; codec validation does not establish authority. */
data class CompanionConfigurationInfo(
    val capabilities: Int,
    val role: Int = 1,
    val maxPayloadBytes: Int = 128,
    val minimumAttMtu: Int = 151,
    val fragmentCount: Int = 1,
    val controllerCount: Int = 1,
    val minorVersion: Int = 2,
)

class CompanionConfigurationFrame(
    val kind: Int,
    val sessionNonce: UInt,
    val exchangeId: UInt,
    payload: ByteArray,
    val minorVersion: Int = 2,
) {
    private val ownedPayload = payload.copyOf()
    val payload: ByteArray get() = ownedPayload.copyOf()
    override fun toString() = "CompanionConfigurationFrame(kind=$kind, identity=redacted, payload=redacted)"
}

data class CompanionTimePayload(
    val kind: Int,
    val code: Int = 0,
    val format: Int = 0,
    val challenge: ULong = 0u,
    val localSecond: UInt = 0u,
) {
    override fun toString() = "CompanionTimePayload(kind=$kind, code=$code, fields=redacted)"
}

data class CompanionRegionPayload(val kind: Int, val status: Int = 0, val revision: ULong = 0u, val selectionId: Int = 0)

object CompanionConfigurationCodec {
    /** Host-engineering only; no default negotiation or runtime activation. */
    const val PROVISIONAL_RADIO_PROFILE = 6
    const val REGION_CAPABILITY = 0x10
    const val NAME_CAPABILITY = 0x40
    const val TIME_CAPABILITY = 0x80
    const val KNOWN_CAPABILITIES = 0xef
    const val MAX_PAYLOAD_BYTES = 128
    const val MAX_RECORD_BYTES = 148
    const val MINIMUM_MTU = 151
    private val infoMagic = byteArrayOf(0x4f,0x54,0x42,0x30)
    private val frameMagic = byteArrayOf(0x4f,0x54,0x43,0x30)
    private val timeMagic = byteArrayOf(0x4f,0x54,0x54,0x43)

    private fun supportedMinor(minor: Int, allowProfile06: Boolean) =
        minor in listOf(2,3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) ||
            allowProfile06 && minor == PROVISIONAL_RADIO_PROFILE

    private fun validInfo(value: CompanionConfigurationInfo, allowProfile06: Boolean = false) = value.role == 1 &&
        (value.minorVersion == 2 && value.capabilities in 0..255 && value.capabilities and KNOWN_CAPABILITIES.inv() == 0 ||
            value.minorVersion in listOf(3, CompanionPublicProfileCodec.PROFILE) && value.capabilities == 0xff ||
            value.minorVersion == CompanionConfirmationCodec.PROFILE && value.capabilities == CompanionConfirmationCodec.CAPABILITIES ||
            allowProfile06 && value.minorVersion == PROVISIONAL_RADIO_PROFILE && value.capabilities == 0xff) &&
        value.capabilities and (NAME_CAPABILITY or TIME_CAPABILITY) != 0 &&
        value.maxPayloadBytes == MAX_PAYLOAD_BYTES && value.minimumAttMtu == MINIMUM_MTU &&
        value.fragmentCount == 1 && value.controllerCount == 1

    /** Capacity/feature compatibility only; this does not authenticate or establish Ready. */
    fun transportCompatible(info: CompanionConfigurationInfo, requiredCapability: Int, mtu: Int,
                            sendCapacity: Int, receiveCapacity: Int, indications: Boolean, allowProfile06: Boolean = false): Boolean =
        validInfo(info,allowProfile06) && (requiredCapability in listOf(NAME_CAPABILITY,TIME_CAPABILITY) || requiredCapability == REGION_CAPABILITY && (info.minorVersion in listOf(3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) || allowProfile06 && info.minorVersion == PROVISIONAL_RADIO_PROFILE)) &&
            info.capabilities and requiredCapability != 0 && mtu in MINIMUM_MTU..65535 &&
            sendCapacity >= MAX_RECORD_BYTES && receiveCapacity >= MAX_RECORD_BYTES && indications

    fun encodeInfo(value: CompanionConfigurationInfo, allowProfile06: Boolean = false): ByteArray? {
        if (!validInfo(value,allowProfile06)) return null
        return ByteArray(16).also {
            infoMagic.copyInto(it); it[5]=value.minorVersion.toByte(); it[6]=1; it[7]=value.capabilities.toByte()
            put(it,8,128u,2); put(it,10,151u,2); it[12]=1; it[13]=1
        }
    }

    fun decodeInfo(bytes: ByteArray, expectedMinorVersion: Int = 2, allowProfile06: Boolean = false): CompanionConfigurationInfo? {
        if(bytes.size != 16 || !magic(bytes,infoMagic) || u8(bytes,4)!=0 || !supportedMinor(expectedMinorVersion,allowProfile06) || u8(bytes,5)!=expectedMinorVersion ||
            u8(bytes,14)!=0 || u8(bytes,15)!=0) return null
        return CompanionConfigurationInfo(u8(bytes,7),u8(bytes,6),get(bytes,8,2).toInt(),
            get(bytes,10,2).toInt(),u8(bytes,12),u8(bytes,13),u8(bytes,5)).takeIf { validInfo(it,allowProfile06) }
    }

    private fun validTime(value: CompanionTimePayload): Boolean {
        if(value.code !in 0..8) return false
        return when(value.kind) {
            1 -> value.code==0 && value.format==0 && value.challenge==0uL && value.localSecond==0u
            2 -> value.code==0 && value.format==0 && value.challenge!=0uL && value.localSecond==0u
            3 -> value.code==0 && value.format in 1..2 && value.challenge!=0uL && value.localSecond<86400u
            4 -> value.format==0 && value.localSecond==0u && (value.code!=0 || value.challenge!=0uL)
            else -> false
        }
    }

    fun encodeTime(value: CompanionTimePayload): ByteArray? {
        if(!validTime(value)) return null
        return ByteArray(24).also {
            timeMagic.copyInto(it);it[4]=1;it[5]=value.kind.toByte();it[6]=value.code.toByte();it[7]=value.format.toByte()
            put(it,8,value.challenge,8);put(it,16,value.localSecond.toULong(),4)
        }
    }

    fun decodeTime(bytes: ByteArray): CompanionTimePayload? {
        if(bytes.size!=24 || !magic(bytes,timeMagic) || u8(bytes,4)!=1 || (20..23).any { u8(bytes,it)!=0 }) return null
        return CompanionTimePayload(u8(bytes,5),u8(bytes,6),u8(bytes,7),get(bytes,8,8),get(bytes,16,4).toUInt())
            .takeIf(::validTime)
    }

    private fun validRegion(value: CompanionRegionPayload): Boolean {
        if(value.selectionId !in 0..65535) return false
        return when(value.kind) {
            1 -> value.status == 0 && value.revision == 0uL && value.selectionId == 0
            2 -> value.status == 0 && value.selectionId > 0
            0x81 -> value.status == 0 && ((value.revision == 0uL && value.selectionId == 0) || (value.revision > 0uL && value.selectionId > 0))
            0x82 -> value.status == 0 && value.revision > 0uL && value.selectionId > 0
            0x83 -> value.status in 1..4 && value.revision == 0uL && value.selectionId == 0
            0x84 -> value.status == 5 && value.revision == 0uL && value.selectionId == 0
            else -> false
        }
    }
    fun encodeRegion(value: CompanionRegionPayload): ByteArray? {
        if(!validRegion(value)) return null
        return ByteArray(24).also {
            byteArrayOf(0x4f,0x54,0x52,0x43).copyInto(it)
            it[4]=1;it[5]=value.kind.toByte();it[6]=value.status.toByte()
            put(it,8,value.revision,8);put(it,16,value.selectionId.toULong(),2)
        }
    }
    fun decodeRegion(bytes: ByteArray): CompanionRegionPayload? {
        if(bytes.size != 24 || !magic(bytes,byteArrayOf(0x4f,0x54,0x52,0x43)) || u8(bytes,4)!=1 ||
            u8(bytes,7)!=0 || (18..23).any { u8(bytes,it)!=0 }) return null
        return CompanionRegionPayload(u8(bytes,5),u8(bytes,6),get(bytes,8,8),get(bytes,16,2).toInt()).takeIf(::validRegion)
    }

    private fun validPayload(kind: Int, payload: ByteArray, minorVersion: Int, allowProfile06: Boolean = false): Boolean {
        if(!supportedMinor(minorVersion,allowProfile06) || payload.size>MAX_PAYLOAD_BYTES) return false
        if(minorVersion == PROVISIONAL_RADIO_PROFILE && kind == 0x83) return CompanionRadioEventCodec.decodeEvent(payload) != null
        return when(kind) {
            1,2,0x81,0x82,0x83 -> true // Existing semantic validation remains a separate dispatch gate.
            4 -> CompanionNamePayloadCodec.decode(payload)?.kind in listOf(CompanionNameKind.READ,CompanionNameKind.WRITE)
            0x86 -> CompanionNamePayloadCodec.decode(payload)?.kind in listOf(CompanionNameKind.SNAPSHOT,
                CompanionNameKind.APPLIED,CompanionNameKind.REJECTED,CompanionNameKind.UNCERTAIN)
            5 -> decodeTime(payload)?.kind in listOf(1,3)
            0x87 -> decodeTime(payload)?.kind in listOf(2,4)
            6 -> (minorVersion in listOf(3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) || allowProfile06 && minorVersion == PROVISIONAL_RADIO_PROFILE) && decodeRegion(payload)?.kind in listOf(1,2)
            0x88 -> (minorVersion in listOf(3,CompanionPublicProfileCodec.PROFILE,CompanionConfirmationCodec.PROFILE) || allowProfile06 && minorVersion == PROVISIONAL_RADIO_PROFILE) && decodeRegion(payload)?.kind in listOf(0x81,0x82,0x83,0x84)
            CompanionLocationCodec.REQUEST_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionLocationCodec.validCommand(payload)
            CompanionLocationCodec.RESPONSE_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionLocationCodec.validReply(payload)
            CompanionGroupConfigurationCodec.REQUEST_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                if (CompanionServerDirectCodec.owns(payload)) CompanionServerDirectCodec.decodeCommand(payload) != null
                else if (CompanionGroupNearbyCodec.owns(payload)) CompanionGroupNearbyCodec.decodeCommand(payload) != null
                else CompanionGroupConfigurationCodec.validCommand(payload)
            CompanionGroupConfigurationCodec.RESPONSE_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                if (CompanionServerDirectCodec.owns(payload)) CompanionServerDirectCodec.decodeResult(payload) != null
                else if (CompanionGroupNearbyCodec.owns(payload)) CompanionGroupNearbyCodec.decodeResult(payload) != null
                else CompanionGroupConfigurationCodec.decodeResult(payload) != null
            CompanionDirectConfigurationCodec.REQUEST_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionDirectConfigurationCodec.decodeCommand(payload) != null
            CompanionDirectConfigurationCodec.RESPONSE_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionDirectConfigurationCodec.decodeResult(payload) != null
            // The V1 version check (D-352): on profile 5 only.
            CompanionCompatibilityCodec.REQUEST_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionCompatibilityCodec.decodeRequest(payload) != null
            CompanionCompatibilityCodec.RESPONSE_KIND -> minorVersion == CompanionPublicProfileCodec.PROFILE &&
                CompanionCompatibilityCodec.decodeReply(payload) != null
            7 -> minorVersion == CompanionConfirmationCodec.PROFILE && CompanionConfirmationCodec.decode(payload)?.op in listOf(1,2,3)
            0x89 -> minorVersion == CompanionConfirmationCodec.PROFILE && CompanionConfirmationCodec.decode(payload)?.op in listOf(4,5)
            CompanionPublicProfileCodec.REQUEST -> (minorVersion == CompanionPublicProfileCodec.PROFILE || allowProfile06 && minorVersion == PROVISIONAL_RADIO_PROFILE) &&
                CompanionPublicProfileCodec.decode(payload)?.kind in listOf(1,2)
            CompanionPublicProfileCodec.RESPONSE -> (minorVersion == CompanionPublicProfileCodec.PROFILE || allowProfile06 && minorVersion == PROVISIONAL_RADIO_PROFILE) &&
                CompanionPublicProfileCodec.decode(payload)?.kind in listOf(0x81,0x82,0x83,0x84)
            CompanionDeviceParameterPages.REQUEST ->
                (minorVersion == CompanionPublicProfileCodec.PROFILE || minorVersion == PROVISIONAL_RADIO_PROFILE) &&
                    CompanionDeviceParameterPages.validRequest(payload)
            CompanionDeviceParameterPages.RESPONSE -> minorVersion == CompanionPublicProfileCodec.PROFILE ||
                (minorVersion == PROVISIONAL_RADIO_PROFILE && CompanionDeviceParameterPages.validResponse(payload))
            else -> false
        }
    }

    fun encodeFrame(value: CompanionConfigurationFrame, allowProfile06: Boolean = false): ByteArray? {
        val payload=value.payload
        if(value.sessionNonce==0u || value.exchangeId==0u || !validPayload(value.kind,payload,value.minorVersion,allowProfile06)) return null
        return ByteArray(20+payload.size).also {
            frameMagic.copyInto(it);it[5]=value.minorVersion.toByte();it[6]=value.kind.toByte();it[17]=1
            put(it,8,value.sessionNonce.toULong(),4);put(it,12,value.exchangeId.toULong(),4)
            put(it,18,payload.size.toULong(),2);payload.copyInto(it,20)
        }
    }

    fun decodeFrame(bytes: ByteArray, expectedMinorVersion: Int = 2, allowProfile06: Boolean = false): CompanionConfigurationFrame? {
        if(bytes.size !in 20..MAX_RECORD_BYTES || !magic(bytes,frameMagic) || u8(bytes,4)!=0 ||
            !supportedMinor(expectedMinorVersion,allowProfile06) || u8(bytes,5)!=expectedMinorVersion || u8(bytes,7)!=0 || u8(bytes,16)!=0 || u8(bytes,17)!=1 ||
            get(bytes,18,2).toInt()!=bytes.size-20) return null
        val session=get(bytes,8,4).toUInt();val exchange=get(bytes,12,4).toUInt()
        val payload=bytes.copyOfRange(20,bytes.size);val kind=u8(bytes,6)
        if(session==0u || exchange==0u || !validPayload(kind,payload,u8(bytes,5),allowProfile06)) return null
        return CompanionConfigurationFrame(kind,session,exchange,payload,u8(bytes,5))
    }

    /**
     * #581 review: the frame's envelope alone (magic, profile, session, exchange, length), with its payload unchecked.
     * Only for telling a version check answer this app can't read from a broken frame.
     */
    fun decodeEnvelope(bytes: ByteArray, expectedMinorVersion: Int): CompanionConfigurationFrame? {
        if(bytes.size !in 20..MAX_RECORD_BYTES || !magic(bytes,frameMagic) || u8(bytes,4)!=0 || u8(bytes,5)!=expectedMinorVersion ||
            u8(bytes,7)!=0 || u8(bytes,16)!=0 || u8(bytes,17)!=1 || get(bytes,18,2).toInt()!=bytes.size-20) return null
        val session=get(bytes,8,4).toUInt();val exchange=get(bytes,12,4).toUInt()
        if(session==0u || exchange==0u) return null
        return CompanionConfigurationFrame(u8(bytes,6),session,exchange,bytes.copyOfRange(20,bytes.size),expectedMinorVersion)
    }

    private fun magic(bytes: ByteArray, expected: ByteArray) = expected.indices.all { bytes[it]==expected[it] }
    private fun u8(bytes: ByteArray,index: Int) = bytes[index].toInt() and 255
    private fun get(bytes: ByteArray,offset: Int,count: Int): ULong {
        var value=0uL
        repeat(count) { value=value or (u8(bytes,offset+it).toULong() shl (8*it)) }
        return value
    }
    private fun put(bytes: ByteArray,offset: Int,value: ULong,count: Int) {
        repeat(count) { bytes[offset+it]=(value shr (8*it)).toByte() }
    }
}
