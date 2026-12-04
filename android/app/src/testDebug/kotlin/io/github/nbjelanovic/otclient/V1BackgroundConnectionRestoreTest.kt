package io.github.nbjelanovic.otclient

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** I-223: the Background connection choice is kept in the app's storage across process restarts. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class V1BackgroundConnectionRestoreTest {
    private val app get() = RuntimeEnvironment.getApplication()

    @Before fun clean() {
        check(app.getSharedPreferences(AndroidBackgroundConnectionChoice.FILE, 0).edit().clear().commit())
    }

    @Test fun theChoiceIsKeptInTheAppsStorage() {
        assertFalse(AndroidBackgroundConnectionChoice(app).load())
        AndroidBackgroundConnectionChoice(app).save(true)
        assertTrue(AndroidBackgroundConnectionChoice(app).load())
        AndroidBackgroundConnectionChoice(app).save(false)
        assertFalse(AndroidBackgroundConnectionChoice(app).load())
    }

    @Test fun aNewInstanceReadsWhatAnEarlierOneSaved() {
        AndroidBackgroundConnectionChoice(app).save(true)
        // A stopped and reopened app reads the same file.
        assertTrue(app.getSharedPreferences(AndroidBackgroundConnectionChoice.FILE, 0)
            .getBoolean(AndroidBackgroundConnectionChoice.KEY_ON, false))
    }
}
