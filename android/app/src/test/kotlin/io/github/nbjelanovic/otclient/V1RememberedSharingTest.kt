package io.github.nbjelanovic.otclient

import android.app.Application
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * D-346 (I-431): whom this phone shares its location with is kept in one app-private file, outside backups, across an
 * app restart: the other device's key and the on flag only. Stop sharing removes the person.
 */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], manifest = Config.NONE, application = Application::class)
class V1RememberedSharingTest {
    private lateinit var context: Application
    private val file get() = context.noBackupFilesDir.resolve("v1-shared-people")
    private val ana = ByteArray(32) { (it + 1).toByte() }
    private val ben = ByteArray(32) { (it + 0x40).toByte() }

    @Before fun clean() {
        context = RuntimeEnvironment.getApplication()
        file.delete()
        file.resolveSibling("v1-shared-people.previous").delete()
        V1RememberedSharing.reset()
    }

    @After fun done() { V1RememberedSharing.reset() }

    private fun restart() {
        V1RememberedSharing.reset()
        V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(context))
    }

    @Test fun aPersonIsRememberedAcrossARestartAndForgottenOnStop() {
        V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(context))
        V1RememberedSharing.remember(ana)
        V1RememberedSharing.remember(ben)
        restart()
        assertTrue(V1RememberedSharing.shares(ana))
        assertTrue(V1RememberedSharing.shares(ben))
        V1RememberedSharing.forget(ana)
        restart()
        assertFalse(V1RememberedSharing.shares(ana))
        assertTrue(V1RememberedSharing.shares(ben))
    }

    @Test fun theFileHoldsOnlyKeysAndTheOnFlag() {
        V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(context))
        V1RememberedSharing.remember(ana)
        val lines = file.readText(Charsets.US_ASCII).split('\n')
        assertEquals("MTP1", lines[0])
        assertEquals(listOf(ana.joinToString("") { "%02x".format(it) } + ":1"), lines.drop(1))
    }

    @Test fun aDamagedFileOrAWrongKeyRemembersNoOne() {
        file.writeText("MTP1\nnot-a-key:1\n" + "ab".repeat(32) + ":0\n", Charsets.US_ASCII)
        V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(context))
        assertFalse(V1RememberedSharing.shares(ByteArray(32) { 0xab.toByte() }))
        file.writeText("XXXX\n" + "ab".repeat(32) + ":1\n", Charsets.US_ASCII)
        restart()
        assertFalse(V1RememberedSharing.shares(ByteArray(32) { 0xab.toByte() }))
        V1RememberedSharing.remember(ByteArray(5))  // not a device key: ignored
        assertFalse(V1RememberedSharing.shares(ByteArray(5)))
    }

    @Test fun atMostSixtyFourPeopleTheOldestMakesRoom() {
        V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(context))
        val people = (0 until 65).map { n -> ByteArray(32) { (n + it).toByte() } }
        people.forEach(V1RememberedSharing::remember)
        assertFalse(V1RememberedSharing.shares(people.first()))
        assertTrue(V1RememberedSharing.shares(people.last()))
        restart()
        assertTrue(V1RememberedSharing.shares(people.last()))
    }
}
