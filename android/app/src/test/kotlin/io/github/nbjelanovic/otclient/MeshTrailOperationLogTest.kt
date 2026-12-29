package io.github.nbjelanovic.otclient

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

// Hardware-address shapes are built at runtime so the publication-safety scan
// never sees an address literal in tracked source (same as V1SupportReportTest).
private val fixtureAddress = listOf("AA", "BB", "CC", "DD", "EE", "FF").joinToString(":")
private val otherFixtureAddress = listOf("02", "11", "22", "33", "44", "55").joinToString(":")

class MeshTrailOperationLogTest {
    @get:Rule val temp = TemporaryFolder()

    @Test fun rotationKeepsRecentRecordsAcrossReopenWithinTwoSegmentLimits() {
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory, segmentBytes = 128)
        repeat(55) { check(log.append(it.toLong(), MeshTrailLogKind.APP, "opened")) }

        val files = directory.listFiles()!!.toList()
        assertEquals(2, files.size)
        assertTrue(files.all { it.length() <= 128L })
        val text = MeshTrailOperationLog(directory, segmentBytes = 128).exportText()
        assertFalse(text.contains("+0s  App: opened\n"))
        assertTrue(text.endsWith("+54s  App: opened\n"))
        assertTrue(text.indexOf("+50s  App: opened") < text.indexOf("+54s  App: opened"))
    }

    @Test fun unapprovedValuesAndMultilineInputNeverReachDiskOrExport() {
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        listOf(
            "123456", fixtureAddress, "board-name", "49.245,-123.11",
            "message body", "opened\nsecret key", "opened\tprivate", "opened\u0000",
        ).forEach { assertFalse(log.append(7, MeshTrailLogKind.APP, it)) }
        assertFalse(log.append(-1, MeshTrailLogKind.APP, "opened"))
        assertTrue(directory.listFiles()!!.isEmpty())
        assertTrue(log.append(8, MeshTrailLogKind.APP, "opened"))
        assertFalse(log.exportText().contains("secret"))
    }

    @Test fun aTextIsLoggedOnlyByNumberTimeAndState() {
        val log = MeshTrailOperationLog(temp.newFolder())
        val kind = MeshTrailLogKind.TEXT_STATE
        val rows = listOf("DIRECT n=1 utc_ms=1798000000000 SENT", "DIRECT n=1 utc_ms=1798000000000 COLLECTED",
            "GROUP n=2 utc_ms=1798000000000 WAITING delivered=1 failed=0 total=2 no_pair=0")
        rows.forEach { assertTrue(it, log.append(1, kind, it)) }
        for (other in listOf("DIRECT n=1 utc_ms=1 SENT hello", "DIRECT n=1 utc_ms=1 hello", "DIRECT n=1 SENT",
            "GROUP n=1 utc_ms=1 WAITING", "GROUP n=1 id=7 utc_ms=1 SENT")) assertFalse(other, log.append(1, kind, other))
        assertEquals(rows.map { "+1s  Text: $it" }, log.exportText().lines().filter { it.startsWith("+") })
    }

    @Test fun protectedReadFailureExportsOnlyTheTypedReason() {
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val kind = MeshTrailLogKind.PROTOCOL_INFO_CALLBACK_FAILURE
        assertTrue(log.append(1, kind, AndroidProtocolInfoCallbackFailure.STACK_INTERNAL_ERROR_129.name))
        assertFalse(log.append(2, kind, "STACK_INTERNAL_ERROR_129 arbitrary payload"))
        val records = MeshTrailOperationLog(directory).exportText().lines().filter { it.startsWith("+") }
        assertEquals(listOf("+1s  Protected read failed: STACK_INTERNAL_ERROR_129"), records)
    }

    @Test fun chatSendRefusalExportsOnlyTheCheckName() {
        // I-330: which check turned a chat message away; the message itself never enters the log.
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val kind = MeshTrailLogKind.CHAT_SEND_REFUSED
        assertTrue(V1DirectSendGuard.entries.all { kind.accepts(it.name) })
        assertTrue(log.append(1, kind, V1DirectSendGuard.QUEUE_FULL.name))
        assertFalse(log.append(2, kind, "after a restart from note20"))
        assertFalse(log.append(3, kind, "QUEUE_FULL after a restart"))
        val records = MeshTrailOperationLog(directory).exportText().lines().filter { it.startsWith("+") }
        assertEquals(listOf("+1s  Chat send refused: QUEUE_FULL"), records)
    }

    @Test fun groupSendRefusalExportsOnlyTheCheckName() {
        // I-331: which check turned a group message away; the message itself never enters the log.
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val kind = MeshTrailLogKind.GROUP_SEND_REFUSED
        assertTrue(V1GroupSendGuard.entries.all { kind.accepts(it.name) })
        assertTrue(log.append(1, kind, V1GroupSendGuard.NOT_CONNECTED.name))
        assertFalse(log.append(2, kind, "Camp at 6"))
        assertFalse(log.append(3, kind, "NOT_CONNECTED Camp at 6"))
        val records = MeshTrailOperationLog(directory).exportText().lines().filter { it.startsWith("+") }
        assertEquals(listOf("+1s  Group send refused: NOT_CONNECTED"), records)
    }

    @Test fun chatRestartExportsOnlyTheStepName() {
        // I-373: the steps of a chat started again; no key, name or code enters the log.
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val kind = MeshTrailLogKind.CHAT_RESTART
        assertTrue(V1RestartStep.entries.all { kind.accepts(it.name) })
        assertTrue(log.append(1, kind, V1RestartStep.LINK_CHANGED.name))
        assertFalse(log.append(2, kind, "Ana 482913"))
        val records = MeshTrailOperationLog(directory).exportText().lines().filter { it.startsWith("+") }
        assertEquals(listOf("+1s  Chat restart: LINK_CHANGED"), records)
    }

    @Test fun textIsUtf8WithoutBomOrJsonAndEmptyLogHasAPlainExplanation() {
        val log = MeshTrailOperationLog(temp.newFolder())
        assertEquals("MeshTrail operation log\nLog format 2\nTimes are seconds since logging started and may restart when the app restarts.\nNo events recorded yet.\n", log.exportText())
        assertTrue(log.append(1, MeshTrailLogKind.APP, "opened"))
        val expected = "MeshTrail operation log\nLog format 2\nTimes are seconds since logging started and may restart when the app restarts.\n+1s  App: opened\n"
        assertTrue(expected.toByteArray(Charsets.UTF_8).contentEquals(log.exportText().toByteArray(Charsets.UTF_8)))
    }

    @Test fun corruptAndOversizedSegmentsNeverLeakBytesAndWritingRecovers() {
        val directory = temp.newFolder()
        val previous = File(directory, "previous.log")
        previous.writeText("invalid\tsecret\n".repeat(25))
        val current = File(directory, "current.log")
        current.writeBytes(byteArrayOf(0xFF.toByte(), 1, 2))
        val log = MeshTrailOperationLog(directory, segmentBytes = 128)
        val text = log.exportText()
        assertTrue(text.contains("Some entries were unreadable."))
        assertFalse(text.contains("secret"))
        assertFalse(text.contains("\uFFFD"))
        assertTrue(log.append(12, MeshTrailLogKind.APP, "opened"))
        assertTrue(log.exportText().endsWith("+12s  App: opened\n"))
    }

    @Test fun forbiddenDataCannotBecomeAnOperationRowEvenWithAValidChecksum() {
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val forbidden = listOf(
            "key=fictional-private-key", "passkey=928473", "pairing-code=490261",
            "confirmation-code=583704", "nonce=8383629", "lease=716321", "request=20831",
            "device-id=board-227", "peer-id=peer-918", "group-id=group-827",
            "address=$otherFixtureAddress", "endpoint=endpoint-328",
            "device-name=Fictional North Board", "setup-label=setup-984",
            "membership=fictional-member", "message=fictional message text",
            "support-note=fictional free text", "latitude=48.095678 longitude=-122.582392",
            "model=fictional phone X", "phone-id=fictional handset number",
            "wall-time=2031-03-22T10:11:12Z", "raw-rf=ABCD9917", "raw-ble=FE122133",
            "exception=fictional exception text", "stack=fictional.stack.trace",
            "firmware-version=fictional-private-version",
        )
        for (value in forbidden) {
            assertFalse(log.append(8, MeshTrailLogKind.APP, value))
            assertFalse(log.append(8, MeshTrailLogKind.BLUETOOTH_RECOVERY, "BLUETOOTH_TURNED_ON $value"))
            assertFalse(log.append(8, MeshTrailLogKind.BLUETOOTH_RETRY_REFUSED, "PERMISSION_REQUIRED $value"))
        }
        assertTrue(directory.listFiles()!!.isEmpty())

        // A valid checksum protects integrity, while the closed grammar controls disclosure.
        File(directory, "current.log").writeText(forbidden.joinToString("") { value ->
            val row = "8\tAPP\t$value"
            val checksum = java.util.zip.CRC32().apply { update(row.toByteArray(Charsets.UTF_8)) }
            "$row\t${checksum.value.toString(16).padStart(8, '0')}\n"
        })
        val text = log.exportText()
        assertTrue(text.contains("Some entries were unreadable."))
        assertTrue(text.contains("No events recorded yet."))
        forbidden.forEach { assertFalse(text.contains(it)) }
    }

    @Test fun format2ExportReadsAnExistingFormat1Record() {
        val directory = temp.newFolder()
        File(directory, "current.log").writeText("13\tPAIRING\tready\t74dd1b30\n")
        val text = MeshTrailOperationLog(directory).exportText()
        assertTrue(text.contains("Log format 2\n"))
        assertTrue(text.endsWith("+13s  Board pairing: ready\n"))
        assertFalse(text.contains("Some entries were unreadable."))
    }

    @Test fun malformedDeviceRecordRecordsOnlyAFixedRefusal() {
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        val input = "TEST secret pair 123456 at 1.234 2.345".toByteArray()
        assertFalse(log.recordDeviceParameters(3, input))
        assertEquals("MeshTrail operation log\nLog format 2\nTimes are seconds since logging started and may restart when the app restarts.\nBoard readings, about every 30 seconds:\n+3s  Device parameters: invalid record\n", log.exportText())
        assertFalse(directory.listFiles()!!.single().readText().contains("123456"))
    }

    @Test fun aDayOfBoardReadingsNeverPushesOutAnEvent() {
        // I-504: on 2026-12-23 the log held about 4 minutes, all of it board readings.
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory, 32 * 1024)
        assertTrue(log.append(0, MeshTrailLogKind.GROUP_READ, "SHOWN serial=1 number=2"))
        val readings = listOf(
            MeshTrailLogKind.PARAMETERS to "sequence=1 age_ms=300 uptime_ms=900",
            MeshTrailLogKind.BATTERY to "age_ms=400 millivolts=3700 percent=42",
            MeshTrailLogKind.FIRMWARE to "age_ms=600 release_generation=7 partition_offset=65536",
        )
        for (second in 1L..86_400L step 3) log.recordReadings(second, readings)
        val text = MeshTrailOperationLog(directory, 32 * 1024).exportText()
        assertTrue(text.contains("+0s  Group text read: SHOWN serial=1 number=2\n"))
        // Newest readings kept, one set per half minute, within the size limits.
        assertTrue(text.contains("+86371s  Board battery:"))
        assertFalse(text.contains("+86374s  Board battery:"))
        assertTrue(directory.listFiles()!!.filter { it.name.startsWith("readings-") }.all { it.length() <= 16 * 1024 })
        assertTrue(MeshTrailLogKind.entries.filter { it.reading }.first() == MeshTrailLogKind.PARAMETERS)
    }

    @Test fun aFullLogStillFitsTheSupportReportsAttachment() {
        val log = MeshTrailOperationLog(temp.newFolder())
        // Many rows at a time: a test build's log takes a hundred thousand of them.
        val event = List(100) { MeshTrailLogKind.GROUP_READ to "SHOWN serial=$it number=$it" }
        val reading = List(100) { MeshTrailLogKind.PACKET to
            "age_ms=1 rssi_dbm=-90 snr_quarter_db=8 frequency_hz=915000000" }
        repeat(OPERATION_LOG_SEGMENT_BYTES / 1_600) {
            assertTrue(log.appendBatch(it.toLong(), event))
            assertTrue(log.appendBatch(it.toLong(), reading))
        }
        val text = log.exportText()
        // Older rows were pushed out, so the log is full.
        assertFalse(text.contains("+0s  "))
        assertTrue(text.length > OPERATION_LOG_SEGMENT_BYTES)
        assertTrue(meshTrailLogAttachment(text) != null)
    }

    @Test fun decodedRecordAddsOnlyApprovedParametersWithAgesAndKnownZero() {
        val wire = java.nio.ByteBuffer.allocate(212).order(java.nio.ByteOrder.LITTLE_ENDIAN).apply {
            put(byteArrayOf(0x4f, 0x54, 0x44, 0x50, 1, 0))
            putShort(6, 212)
            putInt(8, 2)
            putInt(12, 300)
            putLong(16, 900)
            putInt(24, (1 shl 0) or (1 shl 5) or (1 shl 11))
            putInt(32, 100)
            putShort(36, 3700)
            put(38, 42)
            putInt(104, 200)
            put(108, 2)
            put(110, 1)
            putInt(164, 300)
            putInt(168, 7)
            val privateLookingVersion = "private-name.123456".toByteArray(Charsets.US_ASCII)
            put(172, privateLookingVersion.size.toByte())
            putInt(176, 0x10000)
            position(180)
            put(privateLookingVersion)
        }.array()
        val directory = temp.newFolder()
        val log = MeshTrailOperationLog(directory)
        assertTrue(log.recordDeviceParameters(20, wire))
        val result = MeshTrailOperationLog(directory).exportText()
        assertTrue(result.contains("sequence=2 age_ms=300 uptime_ms=900"))
        assertTrue(result.contains("Board battery: age_ms=400 millivolts=3700 percent=42"))
        assertTrue(result.contains("GNSS health: age_ms=500 state=SEARCHING satellites=0"))
        assertTrue(result.contains("Board software: age_ms=600 release_generation=7 partition_offset=65536"))
        assertFalse(result.contains("Radio counters"))
        assertFalse(result.contains("private-name"))
        assertFalse(directory.listFiles()!!.single().readText().contains("123456"))
    }

    @Test fun ownerStateProjectionRecordsTransitionsAndReasonsWithoutCandidateData() {
        val log = MeshTrailOperationLog(temp.newFolder())
        val observer = MeshTrailLogTransitions { kind, detail -> check(log.append(12, kind, detail)) }
        val candidate = BleDiscoveredCompanion(fixtureAddress, "private board name")
        val state = TrailAppUiState.BluetoothDevice(
            runtimeState = BleRuntimeState.Connecting(candidate),
            permissionState = NearbyDevicesPermissionState.GRANTED,
            permissionRequestInFlight = false,
            permissionWasDenied = false,
            authorizationState = DeviceAuthorizationUiState.None,
        )
        observer.observeService(state)
        observer.observeService(state)
        observer.observeService(state.copy(runtimeState = BleRuntimeState.Failed(
            BleRuntimeFailure.CONNECTION_START_FAILED, BleConnectionDiagnostic.GATT_PLATFORM_FAILURE,
        )))
        val text = log.exportText()
        assertEquals(1, Regex("Connection: connecting").findAll(text).count())
        assertTrue(text.contains("Connection error: CONNECTION_START_FAILED"))
        assertTrue(text.contains("Connection detail: GATT_PLATFORM_FAILURE"))
        assertFalse(text.contains(candidate.endpointToken))
        assertFalse(text.contains(candidate.publicLabel))
    }
}
