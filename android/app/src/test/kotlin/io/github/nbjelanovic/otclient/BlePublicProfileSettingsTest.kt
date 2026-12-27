package io.github.nbjelanovic.otclient

import io.github.nbjelanovic.otprotocol.*
import kotlin.test.*

class BlePublicProfileSettingsTest {
    private class Fixture(val minor: Int = 5) {
        val context=V1NameContext(1,2,3,4,5,6,7u,null,checkNotNull(V1SetupSessionToken.create(ByteArray(16){1})))
        var current=true; var next=11u; var sentOkay=true
        val sent=mutableListOf<CompanionConfigurationFrame>()
        val session=BleConfigurationSession(context,{current},{next++},{ bytes ->
            sent+=checkNotNull(CompanionConfigurationCodec.decodeFrame(bytes,minor));sentOkay
        },{ 0u to 1 },{},minor)
        fun name() {
            assertTrue(session.readName())
            assertTrue(session.receive(CompanionConfigurationFrame(0x86,7u,sent.last().exchangeId,
                checkNotNull(CompanionNamePayloadCodec.encode(CompanionNamePayload(CompanionNameKind.SNAPSHOT,1u,"Camp"))),minor)))
        }
        fun region() {
            assertTrue(session.readRegion())
            assertTrue(session.receive(CompanionConfigurationFrame(0x88,7u,sent.last().exchangeId,
                checkNotNull(CompanionConfigurationCodec.encodeRegion(CompanionRegionPayload(0x81,revision=1u,selectionId=12))),minor)))
        }
        fun prepared() { name();region() }
        fun reply(value: CompanionPublicProfilePayload, nonce: UInt=7u, exchange: UInt=sent.last().exchangeId,
                  version: Int=minor) = CompanionConfigurationFrame(0x8a,nonce,exchange,
            checkNotNull(CompanionPublicProfileCodec.encode(value)),version)
        fun read(revision: ULong=0u, name: String="", visible: Boolean=true) {
            assertTrue(session.readPublicProfile())
            assertTrue(session.receive(reply(CompanionPublicProfilePayload(0x81,revision=revision,name=name,visible=visible))))
        }
    }

    @Test fun FreshNameRegionAndProfileReadAreRequiredBeforeAtomicWrite() {
        val f=Fixture()
        assertFalse(f.session.readPublicProfile());f.name()
        assertFalse(f.session.readPublicProfile());f.region()
        assertFalse(f.session.writePublicProfile("Trail Person",false))
        f.read();assertEquals(0uL,f.session.state.publicRevision);assertEquals(false,f.session.state.publiclyDiscoverable)
        assertTrue(f.session.writePublicProfile("Trail Person",false))
        val request=assertNotNull(CompanionPublicProfileCodec.decode(f.sent.last().payload))
        assertEquals(0uL,request.revision);assertFalse(request.visible)
        assertNull(f.session.state.publicName);assertNull(f.session.state.publiclyDiscoverable)
        assertTrue(f.session.receive(f.reply(CompanionPublicProfilePayload(0x82,revision=1u,name="Trail Person",visible=false))))
        assertEquals("Trail Person",f.session.state.publicName);assertEquals(false,f.session.state.publiclyDiscoverable)
        assertEquals(1uL,f.session.state.publicRevision)
        assertTrue(V1OnboardingProjection.publicVerified(f.session.state));assertFalse(V1OnboardingProjection.radioTransmissionAllowed)
    }

    private fun Fixture.nameReply(kind: CompanionNameKind, revision: ULong, name: String = "") =
        CompanionConfigurationFrame(0x86,7u,sent.last().exchangeId,
            checkNotNull(CompanionNamePayloadCodec.encode(CompanionNamePayload(kind,revision,name))),minor)
    private fun Fixture.profile(revision: ULong, name: String, visible: Boolean) =
        reply(CompanionPublicProfilePayload(0x82,revision=revision,name=name,visible=visible))
    private fun Fixture.request() = assertNotNull(CompanionPublicProfileCodec.decode(sent.last().payload))

    @Test fun OneSaveWritesBothNamesAndKeepsDiscoverable() {
        // D-423 (I-555): one name; Discoverable is not part of it.
        for(visible in listOf(true,false)) {
            val f=Fixture();f.prepared();f.read(4u,"Board A",visible)
            assertTrue(f.session.savePersonName("Megan"))
            assertEquals("Megan",f.request().name);assertEquals(visible,f.request().visible)
            assertEquals(V1NameSave.SAVING,f.session.state.nameSave)
            assertTrue(f.session.receive(f.profile(5u,"Megan",visible)))
            // Half is done: still saving, nothing says it is saved.
            assertEquals(V1NameSave.SAVING,f.session.state.nameSave);assertTrue(f.session.busy)
            assertFalse("saved" in f.session.state.notice)
            assertEquals(4,f.sent.last().kind)
            assertTrue(f.session.receive(f.nameReply(CompanionNameKind.APPLIED,2u,"Megan")))
            assertEquals(V1NameSave.SAVED,f.session.state.nameSave);assertEquals("Megan",f.session.state.deviceName)
            assertTrue(f.session.readPublicProfile())
        }
    }

    @Test fun AFailedPublicNameLeavesTheDeviceNameAlone() {
        val f=Fixture();f.prepared();f.read(4u,"Board A",true)
        assertTrue(f.session.savePersonName("Megan"));val count=f.sent.size
        f.session.lost(f.sent.last().exchangeId)
        assertEquals(V1NameSave.FAILED,f.session.state.nameSave);assertEquals(count,f.sent.size)
        assertEquals("Camp",f.session.state.deviceName)
        // The reads that follow do not hide the failure.
        f.read(4u,"Board A",true)
        assertEquals(V1NameSave.FAILED,f.session.state.nameSave)
        assertTrue(f.session.savePersonName("Megan"));assertEquals(V1NameSave.SAVING,f.session.state.nameSave)
    }

    @Test fun AFailedDeviceNameIsSaidAsHalfAndSavingAgainDoesOnlyWhatIsMissing() {
        val f=Fixture();f.prepared();f.read(4u,"Board A",true)
        assertTrue(f.session.savePersonName("Megan"));assertTrue(f.session.receive(f.profile(5u,"Megan",true)))
        f.session.lost(f.sent.last().exchangeId)
        assertEquals(V1NameSave.HALF,f.session.state.nameSave)
        f.name();f.read(5u,"Megan",true)
        assertEquals(V1NameSave.HALF,f.session.state.nameSave)
        assertEquals("Camp",V1PersonName.differing(f.session.state));assertEquals("Megan",V1PersonName.shown(f.session.state))
        assertTrue(f.session.savePersonName("Megan"));assertEquals(4,f.sent.last().kind,"the public name is there already")
        assertTrue(f.session.receive(f.nameReply(CompanionNameKind.APPLIED,2u,"Megan")))
        assertEquals(V1NameSave.SAVED,f.session.state.nameSave)
    }

    @Test fun ALostAnswerWhoseNameTheDeviceKeptEndsAsSaved() {
        val f=Fixture();f.prepared();f.read(4u,"Board A",true)
        assertTrue(f.session.savePersonName("Megan"));assertTrue(f.session.receive(f.profile(5u,"Megan",true)))
        f.session.lost(f.sent.last().exchangeId)
        assertTrue(f.session.readName());assertTrue(f.session.receive(f.nameReply(CompanionNameKind.SNAPSHOT,2u,"Megan")))
        assertEquals(V1NameSave.HALF,f.session.state.nameSave)
        f.read(5u,"Megan",true)
        assertEquals(V1NameSave.SAVED,f.session.state.nameSave)
    }

    @Test fun DifferentStoredNamesShowThePublicOneAndChangeNothing() {
        val f=Fixture();f.prepared();f.read(4u,"Board A",true)
        assertEquals("Board A",V1PersonName.shown(f.session.state));assertEquals("Camp",V1PersonName.differing(f.session.state))
        assertTrue(f.sent.none { it.kind==4 && CompanionNamePayloadCodec.decode(it.payload)?.kind==CompanionNameKind.WRITE })
        // A name only one of the two places takes is refused before anything is sent.
        val count=f.sent.size
        assertFalse(V1PersonName.valid("Megan!"));assertFalse(V1PersonName.valid("M".repeat(33)))
        assertFalse(f.session.savePersonName("M".repeat(33)));assertEquals(count,f.sent.size);assertNull(f.session.state.nameSave)
    }

    @Test fun DiscoverableIsWhatTheDeviceDoesNotItsBareSwitch() {
        // I-407 (2026-12-16 bench): after its state was erased the device answered visible with no name, the app
        // showed Discoverable on, and the device was not discoverable (it needs a name too). Discoverable now says
        // what the device does.
        val absent=Fixture();absent.prepared();absent.read()
        assertEquals(false,absent.session.state.publiclyDiscoverable)
        assertNull(absent.session.state.publicName)
        val named=Fixture();named.prepared();named.read(3u,"Trail Person",true)
        assertEquals(true,named.session.state.publiclyDiscoverable)
        val hidden=Fixture();hidden.prepared();hidden.read(3u,"Trail Person",false)
        assertEquals(false,hidden.session.state.publiclyDiscoverable)
        // Turning it on with a name is written and confirmed by the device.
        assertTrue(absent.session.writePublicProfile("Trail Person",true))
        val request=assertNotNull(CompanionPublicProfileCodec.decode(absent.sent.last().payload))
        assertTrue(request.visible);assertEquals("Trail Person",request.name)
        assertTrue(absent.session.receive(absent.reply(CompanionPublicProfilePayload(0x82,revision=1u,name="Trail Person",visible=true))))
        assertEquals(true,absent.session.state.publiclyDiscoverable)
    }

    @Test fun WrongSessionProfileAndExchangeCannotPublishCurrentValues() {
        val f=Fixture();f.prepared();f.session.readPublicProfile()
        val value=CompanionPublicProfilePayload(0x81,revision=1u,name="Trail Person")
        assertFalse(f.session.receive(f.reply(value,nonce=8u)))
        assertFalse(f.session.receive(f.reply(value,version=3)))
        assertFalse(f.session.receive(f.reply(value,exchange=f.sent.last().exchangeId+1u)))
        assertNull(f.session.state.publicName);assertTrue(f.session.busy)
        val old=f.reply(value);f.session.lost(old.exchangeId);assertTrue(f.session.readPublicProfile())
        assertFalse(f.session.receive(old));assertNull(f.session.state.publicName)
        f.current=false;f.session.close();assertFalse(f.session.receive(f.reply(value)))
        assertNull(f.session.state.publicName);assertNull(f.session.state.publicRevision)
    }

    @Test fun UncertainCommitAndInvalidApplyNeverSupplyReusableAuthorityOrRetry() {
        for (fault in listOf("uncertain","revision","name","visibility","lost","send")) {
            val f=Fixture();f.prepared();f.read(4u,"Trail Person",true)
            if(fault=="send") f.sentOkay=false
            val started=f.session.writePublicProfile("Trail Person",false)
            if(fault=="send") assertFalse(started) else assertTrue(started)
            when(fault) {
                "uncertain" -> f.session.receive(f.reply(CompanionPublicProfilePayload(0x84,reason=4)))
                "revision" -> f.session.receive(f.reply(CompanionPublicProfilePayload(0x82,revision=6u,name="Trail Person")))
                "name" -> f.session.receive(f.reply(CompanionPublicProfilePayload(0x82,revision=5u,name="Another Person")))
                "visibility" -> f.session.receive(f.reply(CompanionPublicProfilePayload(0x82,revision=5u,name="Trail Person",visible=true)))
                "lost" -> f.session.lost(f.sent.last().exchangeId)
            }
            assertNull(f.session.state.publicRevision,fault);assertNull(f.session.state.publicName,fault)
            assertNull(f.session.state.publiclyDiscoverable,fault)
            val count=f.sent.size;assertFalse(f.session.writePublicProfile("Trail Person",false));assertEquals(count,f.sent.size)
        }
    }

    @Test fun GenericWireAliasDoesNotBypassProductSemanticValidation() {
        val f=Fixture();f.prepared();assertTrue(f.session.readPublicProfile())
        val invalidAlias=CompanionPublicProfilePayload(0x81,revision=1u,name="!")
        assertNotNull(CompanionPublicProfileCodec.encode(invalidAlias))
        assertTrue(f.session.receive(f.reply(invalidAlias)))
        assertNull(f.session.state.publicName);assertNull(f.session.state.publiclyDiscoverable);assertNull(f.session.state.publicRevision)
        assertFalse(f.session.writePublicProfile("!",true))
    }

    @Test fun LegacyProfileReconfigurationAndMaximumRevisionKeepClosedGates() {
        for(minor in listOf(2,3,CompanionConfirmationCodec.PROFILE)) {
            val f=Fixture(minor);assertFalse(f.session.state.publicProfileAvailable)
            assertFalse(f.session.readPublicProfile());assertFalse(f.session.writePublicProfile("Trail Person",true))
        }
        val f=Fixture();f.prepared();f.read(ULong.MAX_VALUE,"Trail Person",true)
        assertFalse(f.session.writePublicProfile("Trail Person",false))
        assertTrue(f.session.readName());assertNull(f.session.state.publicName);assertNull(f.session.state.publicRevision)
        assertFalse(f.session.readPublicProfile())
    }
}
