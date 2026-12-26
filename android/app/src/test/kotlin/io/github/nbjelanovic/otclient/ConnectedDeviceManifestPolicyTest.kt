package io.github.nbjelanovic.otclient

import java.io.File
import java.security.MessageDigest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class ConnectedDeviceManifestPolicyTest {
    @Test
    fun plaintextInboxStorageAdapterRemainsAppPrivateAndUnwired() {
        val adapter = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidV1InboxStorage.kt",
        ).readText()
        val production = projectDirectory("src/main/kotlin/io/github/nbjelanovic/otclient")
            .walkTopDown().filter { it.isFile && it.extension == "kt" && it.name != "AndroidV1InboxStorage.kt" }.toList()
        assertTrue(adapter.contains("context.noBackupFilesDir.resolve(FILE_NAME)"))
        assertTrue(adapter.contains("AtomicFile"))
        assertTrue(adapter.contains("stream.fd.sync()"))
        assertTrue(adapter.contains("synchronized(FILE_LOCK)"))
        assertTrue(adapter.contains("readLocked()"))
        assertTrue(adapter.contains("val FILE_LOCK = Any()"))
        assertFalse(adapter.contains("getExternalFilesDir"))
        assertFalse(adapter.contains("cacheDir"))
        assertEquals(0, production.sumOf { Regex("AndroidV1InboxStorage\\s*\\(").findAll(it.readText()).count() })
    }

    @Test
    fun fullscreenEditorsResizeAndSampleGalleryRemainsAbsent() {
        val main = projectFile("src/main/AndroidManifest.xml").readText()
        val variant = projectFile("src/v1Test/AndroidManifest.xml").readText()
        fun header(manifest: String, name: String) = Regex("<activity\\b[^>]*>")
            .findAll(manifest).map { it.value }.single { it.contains("android:name=\"$name\"") }
        listOf(header(main, ".MainActivity"), header(variant, ".V1TestMainActivity")).forEach {
            assertTrue(it.contains("android:windowSoftInputMode=\"adjustResize\""))
            assertFalse(it.contains("adjustPan"))
        }
        assertFalse(main.contains("V1ScreenGalleryActivity"))
        assertFalse(variant.contains("V1ScreenGalleryActivity"))
    }

    @Test
    fun supportExportProviderExposesOnlyItsBoundedCacheDirectory() {
        val manifest = projectFile("src/main/AndroidManifest.xml").readText()
        val providers = Regex("<provider\\b[^>]*>[\\s\\S]*?</provider>").findAll(manifest).map { it.value }.toList()
        assertEquals(1, providers.size)
        val provider = providers.single()
        assertTrue(provider.contains("android:name=\"androidx.core.content.FileProvider\""))
        assertTrue(provider.contains("android:authorities=\"\${applicationId}.support-files\""))
        assertTrue(provider.contains("android:exported=\"false\""))
        assertTrue(provider.contains("android:grantUriPermissions=\"true\""))
        assertTrue(provider.contains("android:resource=\"@xml/support_file_paths\""))
        val paths = projectFile("src/main/res/xml/support_file_paths.xml").readText()
        val entries = Regex("<([a-z-]+)\\b[^>]*?/>").findAll(paths).toList()
        assertEquals(1, entries.size)
        assertEquals("cache-path", entries.single().groupValues[1])
        assertTrue(entries.single().value.contains("path=\"support-reports/\""))
    }
    @Test
    fun serviceNotificationUsesInstalledVariantLauncherWithLocalExplicitFallback() {
        val source = projectFile("src/main/kotlin/io/github/nbjelanovic/otclient/TrailConnectedDeviceService.kt").readText()
        val notification = source.substringAfter("private fun buildNotification(): Notification {")
            .substringBefore("private fun nearbyPermissionsGranted")
        assertTrue(notification.contains("packageManager.getLaunchIntentForPackage(packageName)?.component"))
        assertTrue(notification.contains("it.packageName == packageName && it.className.isNotBlank()"))
        assertTrue(notification.contains("Intent(this, MainActivity::class.java)"))
        assertTrue(notification.contains("if (launcher != null) component = launcher"))
        assertTrue(notification.contains("Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP"))
        assertTrue(notification.contains("PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE"))
        assertFalse(source.contains("V1TestMainActivity"))
        assertFalse(source.contains("V1TestLogRuntime"))
    }

    @Test
    fun manifestKeepsConnectedDeviceServiceAndForegroundLocationPermissions() {
        val manifest = projectFile("src/main/AndroidManifest.xml").readText()
        val permissions = Regex("<uses-permission[^>]+android:name=\"([^\"]+)\"")
            .findAll(manifest)
            .map { it.groupValues[1] }
            .toSet()
        assertEquals(
            setOf(
                "android.permission.BLUETOOTH_SCAN",
                "android.permission.BLUETOOTH_CONNECT",
                "android.permission.FOREGROUND_SERVICE",
                "android.permission.FOREGROUND_SERVICE_CONNECTED_DEVICE",
                "android.permission.POST_NOTIFICATIONS",
                // D-257: the saved Background connection switch is restored after a phone restart.
                "android.permission.RECEIVE_BOOT_COMPLETED",
                // I-222: a received Need assistance raises a full-screen alert on a locked phone.
                "android.permission.USE_FULL_SCREEN_INTENT",
                // D-170: group invite QR scanning, asked only when Scan is tapped.
                "android.permission.CAMERA",
                "android.permission.ACCESS_FINE_LOCATION",
                "android.permission.ACCESS_COARSE_LOCATION",
                // D-287 (I-343): the phone feeds its device's location sharing while MeshTrail is closed.
                "android.permission.ACCESS_BACKGROUND_LOCATION",
                "android.permission.FOREGROUND_SERVICE_LOCATION",
            ),
            permissions,
        )
        assertTrue(manifest.contains("android:name=\".TrailConnectedDeviceService\""))
        assertTrue(manifest.contains("android:exported=\"false\""))
        assertTrue(manifest.contains("android:foregroundServiceType=\"connectedDevice|location\""))
        // D-257: exactly one manifest receiver, not exported, for BOOT_COMPLETED only.
        val receivers = Regex("""<receiver\b[\s\S]*?</receiver>""").findAll(manifest).map { it.value }.toList()
        assertEquals(1, receivers.size)
        val boot = receivers.single()
        assertTrue(boot.contains("android:name=\".V1BackgroundConnectionBootReceiver\""))
        assertTrue(boot.contains("android:exported=\"false\""))
        assertEquals(listOf("android.intent.action.BOOT_COMPLETED"),
            Regex("<action android:name=\"([^\"]+)\"").findAll(boot).map { it.groupValues[1] }.toList())
        listOf("INTERNET", "STORAGE", "MANAGE_EXTERNAL_STORAGE").forEach {
            assertFalse(manifest.contains(it))
        }
    }

    @Test
    fun serviceSourceIsNonStickyExplicitAndContainsNoAutoStartPath() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/TrailConnectedDeviceService.kt",
        ).readText()
        assertTrue(source.contains("intent?.action != ACTION_START_FROM_VISIBLE_USER"))
        assertTrue(source.contains("START_NOT_STICKY"))
        assertFalse(source.contains("START_STICKY"))
        assertFalse(source.contains("BOOT_COMPLETED"))
        // D-257: the restart restore is the only other start, and only while the saved switch is On.
        assertTrue(source.contains("intent?.action != ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION"))
        assertTrue(source.contains("!AndroidBackgroundConnectionChoice(this).load()"))
        val boot = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/V1BackgroundConnectionBootReceiver.kt",
        ).readText()
        assertTrue(boot.contains("intent?.action == Intent.ACTION_BOOT_COMPLETED"))
        assertTrue(boot.contains("choice.load()"))
        assertTrue(boot.contains("NearbyDevicesPermissionState.GRANTED"))
        assertFalse(boot.contains("MY_PACKAGE_REPLACED"))
        assertFalse(source.contains("startScan()"))
        assertFalse(source.contains("FakeCompanionTransport"))
        assertTrue(source.contains("FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE"))
        // D-287 (I-343): the location type joins only while this phone's GPS runs for the device.
        assertTrue(source.contains("FOREGROUND_SERVICE_TYPE_LOCATION"))
        assertTrue(source.contains("if (!phoneLocationWanted ||"))
        val permissionGate = source.indexOf("if (!nearbyPermissionsGranted())")
        val promotionGate = source.indexOf("if (!promoteToForeground())")
        val startedOwner = source.indexOf("activateOwner(requireReturningBond = false)")
        assertTrue(permissionGate >= 0 && promotionGate > permissionGate && startedOwner > promotionGate)
        assertTrue(source.contains("override fun onBind(intent: Intent?): IBinder = binder"))
        assertTrue(source.contains("override fun activateReturningOwner(): Boolean = activateOwner(requireReturningBond = true)"))
        assertTrue(source.contains("if (requireReturningBond && !facade.canLookForReturningOwner())"))
        assertTrue(source.contains("catch (_: SecurityException)"))
        assertTrue(source.contains("stopSelfResult(startId)"))
        assertTrue(source.contains("PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE"))
        assertTrue(source.contains("CONNECTED_DEVICE_NOTIFICATION_TITLE"))
        assertTrue(source.contains("CONNECTED_DEVICE_NOTIFICATION_TEXT"))
    }

    @Test
    fun screenStaysOnOnlyDuringCodeChecksThroughTheVisibleWindow() {
        // D-221 Q-13: normal screen timeout; only pairing and group join checks keep the screen on,
        // through the visible view's keepScreenOn flag, never a wake lock.
        val activitySource = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/MainActivity.kt",
        ).readText()
        val frameSource = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/V1AppFrame.kt",
        ).readText()
        assertFalse(activitySource.contains("FLAG_KEEP_SCREEN_ON"))
        assertTrue(frameSource.contains("view.keepScreenOn = true"))
        assertTrue(frameSource.contains("view.keepScreenOn = false"))
        val users = listOf("MainActivity.kt", "V1BoardPairing.kt", "V1BoardGroupPanel.kt").sumOf { name ->
            Regex("V1KeepScreenOnWhile\\(").findAll(
                projectFile("src/main/kotlin/io/github/nbjelanovic/otclient/$name").readText(),
            ).count()
        }
        assertEquals(6, users)
        listOf(activitySource, frameSource).forEach { source ->
            listOf(
                "PowerManager",
                "WakeLock",
                "WAKE_LOCK",
                "setTurnScreenOn",
                "FLAG_TURN_SCREEN_ON",
                "setShowWhenLocked",
                "FLAG_SHOW_WHEN_LOCKED",
                "screenBrightness",
            ).forEach { assertFalse(source.contains(it), it) }
        }
        listOf(
            "PowerManager",
            "WakeLock",
            "WAKE_LOCK",
            "setTurnScreenOn",
            "FLAG_TURN_SCREEN_ON",
            "setShowWhenLocked",
            "FLAG_SHOW_WHEN_LOCKED",
            "screenBrightness",
        ).forEach {
            assertFalse(activitySource.contains(it))
        }

        val serviceSource = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/TrailConnectedDeviceService.kt",
        ).readText()
        assertFalse(serviceSource.contains("FLAG_KEEP_SCREEN_ON"))
    }

    @Test
    fun activityUsesApprovedBriefLaunchArtworkWithoutBlockingMainThread() {
        val activitySource = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/MainActivity.kt",
        ).readText()
        // The D-091 Linked Route artwork (SHA-256 10D9729BC3965CDC96D7B55839E85BF82B0EDA4BFAAD186136BBEB90F47FB89E)
        // ships as two variants after the owner's Batch 1 review: its box made transparent (Dark), and a light
        // version (Light), each pinned below. The boxed original is no longer packaged.
        val homeSource = projectFile("src/main/kotlin/io/github/nbjelanovic/otclient/V1HomeScreen.kt").readText()
        // I-433: once per app process (a rotation keeps it closed); never skipped by restored saved state alone.
        assertTrue(homeSource.contains("splashFinished by remember(launch)"))
        assertTrue(activitySource.contains("alreadyShown = V1LaunchShown.done"))
        assertTrue(homeSource.contains("V1LaunchScreen("))
        // D-339 item 1.2: the logo screen, at least 1.8 s as before, at most 5 s.
        val launchSource = projectFile("src/main/kotlin/io/github/nbjelanovic/otclient/V1LaunchChecks.kt").readText()
        // The owner's Batch 1 review: the same artwork with no box, a light version on the Light look.
        assertTrue(launchSource.contains("R.drawable.limited_underground_trail_dark"))
        assertTrue(launchSource.contains("R.drawable.limited_underground_trail_light"))
        mapOf(
            "dark" to "C225DBE48FBED0C5A7D46C3F7EF20A6BDA0B6749BF4206D7641435BFCFEDEB3B",
            "light" to "27F93763F4655CBEEA4F2468F722F39058765492751C43CF9EAA5F738E19013A",
        ).forEach { (look, sha256) ->
            val bytes = projectFile("src/main/res/drawable-nodpi/limited_underground_trail_$look.png").readBytes()
            // The same 1774 x 887 canvas, with an alpha channel (PNG colour type 6): the box is transparent.
            val header = java.nio.ByteBuffer.wrap(bytes, 16, 8)
            assertEquals(1774, header.int)
            assertEquals(887, header.int)
            assertEquals(6, bytes[25].toInt())
            assertEquals(sha256, MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02X".format(it) })
        }
        assertTrue(launchSource.contains("contentDescription = \"Limited Underground MeshTrail\""))
        assertTrue(launchSource.contains("LAUNCH_MIN_MILLIS = 1_800L"))
        assertTrue(launchSource.contains("delay(LAUNCH_MIN_MILLIS)"))
        assertTrue(launchSource.contains("LAUNCH_CAP_MILLIS = 5_000L"))
        assertFalse(activitySource.contains("Text(\"Limited Underground\""))
        listOf("Thread.sleep", "delay(", "postDelayed", "SplashScreen").forEach {
            assertFalse(activitySource.contains(it))
        }
    }

    @Test
    fun protectedBluetoothBondBroadcastUsesExportedReceiverAndExactCallbackFilters() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val registration = source.substring(
            source.indexOf("private fun registerBondReceiver()"),
            source.indexOf("private fun handleBondBroadcast"),
        )
        assertTrue(registration.contains("IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED)"))
        assertTrue(registration.contains("Context.RECEIVER_EXPORTED"))
        assertFalse(registration.contains("Context.RECEIVER_NOT_EXPORTED"))

        val callback = source.substring(
            source.indexOf("private fun handleBondBroadcast"),
            source.indexOf("private fun handleBondAction"),
        )
        assertTrue(callback.contains("intent?.action != BluetoothDevice.ACTION_BOND_STATE_CHANGED"))
        assertTrue(callback.contains("callbackDevice != device"))
        assertTrue(callback.contains("handleObservedBondState(state, fromPoll = false)"))

        val timeout = source.substring(
            source.indexOf("private val bondTimeout"),
            source.indexOf("private var bondPollActive"),
        )
        assertTrue(timeout.contains("!bondAttemptGate.allows(systemBondGeneration)"))

        val poll = source.substring(
            source.indexOf("private val bondStatePoll"),
            source.indexOf("private val bondReceiver"),
        )
        assertTrue(source.contains("ANDROID_SYSTEM_BOND_POLL_INTERVAL_MILLIS = 100L"))
        assertTrue(poll.contains("activeGatt !== this@PlatformGattLease"))
        assertTrue(poll.contains("!bondPollActive"))
        assertTrue(poll.contains("!bondReceiverRegistered"))
        assertTrue(poll.contains("!bondAttemptGate.allows(systemBondGeneration)"))
        assertTrue(poll.contains("currentSystemBondState()"))
        assertTrue(poll.contains("handleObservedBondState(state, fromPoll = true)"))
        assertTrue(poll.contains("postDelayed(this, ANDROID_SYSTEM_BOND_POLL_INTERVAL_MILLIS)"))
        assertTrue(source.contains("mainHandler.post(bondStatePoll)"))
        assertTrue(source.contains("mainHandler.removeCallbacks(bondStatePoll)"))
        assertTrue(source.contains("bondAttemptGate.end()"))
        assertTrue(source.contains("!bondAttemptGate.allows(systemBondGeneration)"))
        assertTrue(source.contains("systemBond.onBondState(endpointToken, systemBondGeneration, state)"))
        val start = source.substring(
            source.indexOf("override fun start(): Boolean"),
            source.indexOf("private fun requestSystemBond"),
        )
        assertFalse(start.contains("bondPrerequisite.latchFreshAttemptProof()"))

        val bondAction = source.substring(
            source.indexOf("private fun handleBondAction"),
            source.indexOf("private fun cleanupBondAttempt"),
        )
        assertTrue(bondAction.contains("bondPrerequisite.latchFreshAttemptProof()"))
        assertTrue(source.contains("bondPrerequisite.isSatisfied(currentSystemBondState())"))

        val close = source.substring(
            source.indexOf("override fun close()", source.indexOf("private inner class PlatformGattLease")),
            source.indexOf("private fun handleConnectionState"),
        )
        assertTrue(close.contains("bondPrerequisite.clear()"))

        val openGatt = source.substring(
            source.indexOf("private fun openGatt()"),
            source.indexOf("private fun registerBondReceiver"),
        )
        assertTrue(openGatt.indexOf("gatt = opened") < openGatt.indexOf("observer(BleGattEvent.GattOpened)"))
    }

    @Test
    fun addDeviceAndReturningOwnerScansAreDisjointWhileGattDiscoveryStaysBoundToD0() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val scan = source.substring(
            source.indexOf("private inner class PlatformScanLease"),
            source.indexOf("private inner class PlatformGattLease"),
        )
        assertFalse(source.contains("import android.bluetooth.le.ScanFilter"))
        assertFalse(scan.contains("ScanFilter.Builder"))
        assertTrue(scan.contains("scanner.startScan(null, settings, callback)"))
        assertTrue(scan.contains("AndroidPairableAdvertisementPolicy.accepts"))
        assertTrue(scan.contains("AndroidReturningOwnerAdvertisementPolicy.accepts"))
        assertTrue(scan.contains("AndroidReturningOwnerBondAdmissionPolicy.accepts"))
        assertTrue(scan.contains("currentBondState(result.device)"))
        assertFalse(scan.contains("result.device in bondedDevicesAtStart"))
        assertFalse(scan.contains("result.device in currentBonds"))
        assertTrue(scan.contains("if (purpose == ScanPurpose.RETURNING_OWNER)"))
        assertTrue(scan.contains("observer(BleScanEvent.Failed(BleGattFailure.PLATFORM_FAILURE))"))

        val discovery = source.substring(
            source.indexOf("private fun handleServicesDiscovered"),
            source.indexOf("private fun handleProtocolInfoRead"),
        )
        assertTrue(discovery.contains("callbackGatt.getService(gattServiceUuid)"))
        assertFalse(discovery.contains("getService(pairableAdvertisingUuid)"))

        assertTrue(source.contains("val entry = candidates.entries.singleOrNull"))
        assertTrue(source.contains("entry.value.allowSystemBondCreation"))
        assertTrue(
            source.contains(
                "purpose == BleConnectionPurpose.INITIAL_AUTHORIZATION && entry.value.allowSystemBondCreation",
            ),
        )
        val gattStart = source.substring(
            source.indexOf("override fun start()", source.indexOf("private inner class PlatformGattLease")),
            source.indexOf("private fun requestSystemBond"),
        )
        assertTrue(gattStart.contains("if (!allowSystemBondCreation && !alreadyBonded)"))
        assertTrue(gattStart.contains("fail(BleGattFailure.BOND_REQUIRED)"))
        assertEquals(1, Regex("""device\.createBond\(\)""").findAll(source).count())
        val requestSystemBond = source.substring(
            source.indexOf("private fun requestSystemBond"),
            source.indexOf("private fun rejectBondStart"),
        )
        assertTrue(requestSystemBond.contains("device.createBond()"))
        assertFalse(source.contains("device.address"))
    }

    @Test
    fun freshAuthorizationBondsAndDiscoversOnOneExactGattLease() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val gattLeaseStart = source.indexOf("private inner class PlatformGattLease")
        val gattLease = source.substring(gattLeaseStart, source.indexOf("private data class DiscoveredGattProfile"))
        assertEquals(1, Regex("""device\.connectGatt\(""").findAll(gattLease).count())
        assertFalse(gattLease.contains("removeBond("))

        val start = source.substring(
            source.indexOf("override fun start()", gattLeaseStart),
            source.indexOf("private fun requestSystemBond", gattLeaseStart),
        )
        val freshBondBranch = start.substring(
            start.indexOf("AndroidSystemBondAction.RequestSystemBond"),
            start.indexOf("AndroidSystemBondAction.ProceedToGatt"),
        )
        assertTrue(freshBondBranch.contains("bondRequiredAfterConnect = true"))
        assertTrue(freshBondBranch.contains("openGatt()"))
        assertFalse(freshBondBranch.contains("requestSystemBond()"))

        val connection = source.substring(
            source.indexOf("private fun handleConnectionState", gattLeaseStart),
            source.indexOf("private fun discoverServicesOnOwnedGatt", gattLeaseStart),
        )
        assertTrue(connection.contains("newState == BluetoothProfile.STATE_CONNECTED"))
        assertTrue(connection.contains("if (bondRequiredAfterConnect)"))
        assertTrue(connection.contains("requestSystemBond()"))
        assertFalse(connection.contains("discoverServices()"))

        val requestBond = source.substring(
            source.indexOf("private fun requestSystemBond", gattLeaseStart),
            source.indexOf("private fun rejectBondStart", gattLeaseStart),
        )
        assertEquals(1, Regex("""device\.createBond\(\)""").findAll(requestBond).count())

        val bondAction = source.substring(
            source.indexOf("private fun handleBondAction", gattLeaseStart),
            source.indexOf("private fun cleanupBondAttempt", gattLeaseStart),
        )
        val bondedBranch = bondAction.substring(
            bondAction.indexOf("AndroidSystemBondAction.ProceedToGatt"),
            bondAction.indexOf("is AndroidSystemBondAction.Failed"),
        )
        assertTrue(bondedBranch.contains("bondPrerequisite.latchFreshAttemptProof()"))
        // I-028: on the same lease, but only after Android's own look at the services had time to end.
        assertTrue(bondedBranch.contains("mainHandler.postDelayed(newBondSettled, ANDROID_NEW_BOND_SETTLE_MILLIS)"))
        assertFalse(bondedBranch.contains("discoverServicesOnOwnedGatt()"))
        assertFalse(bondedBranch.contains("openGatt()"))

        val discovery = source.substring(
            source.indexOf("private fun discoverServicesOnOwnedGatt", gattLeaseStart),
            source.indexOf("private fun handleServicesDiscovered", gattLeaseStart),
        )
        assertTrue(discovery.contains("val current = gatt ?: return false"))
        assertTrue(discovery.contains("owns(current)"))
        assertTrue(discovery.contains("bondedPrerequisiteSatisfied()"))
        assertTrue(discovery.contains("current.discoverServices()"))
    }

    @Test
    fun serviceChangedUsesOneSameGattRediscoveryWithoutRebondingOrHiddenRefresh() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val leaseStart = source.indexOf("private inner class PlatformGattLease")
        val lease = source.substring(leaseStart, source.indexOf("private data class DiscoveredGattProfile"))
        val callback = lease.substring(
            lease.indexOf("override fun onServiceChanged"),
            lease.indexOf("override fun start()"),
        )
        assertTrue(callback.contains("handleServiceChanged(callbackGatt)"))
        assertFalse(callback.contains("fail(BleGattFailure.PLATFORM_FAILURE)"))
        assertTrue(lease.contains("AndroidServiceChangedDiscoveryGate()"))
        assertTrue(lease.contains("retryDiscoveryAfterServiceChanged()"))
        assertTrue(lease.contains("current.discoverServices()"))
        assertTrue(lease.contains("mainHandler.removeCallbacks(serviceChangedFailureGrace)"))
        assertTrue(lease.contains("mainHandler.removeCallbacks(serviceRediscovery)"))
        assertFalse(lease.contains("refresh()"))
        assertEquals(1, Regex("""device\.connectGatt\(""").findAll(lease).count())
        assertEquals(1, Regex("""device\.createBond\(\)""").findAll(lease).count())
        assertFalse(lease.contains("removeBond("))
    }

    @Test
    fun resetVerificationUsesExactBoundedReceiptWithoutPersistingDeviceIdentity() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val verificationFactory = source.substring(
            source.indexOf("override fun createFactoryResetVerificationScan"),
            source.indexOf("override fun completeFactoryResetVerification"),
        )
        assertTrue(verificationFactory.contains("resetReceiptStore.load() != receipt"))
        assertTrue(verificationFactory.contains("expectedResetReceipt = receipt"))
        assertTrue(verificationFactory.contains("ANDROID_FACTORY_RESET_VERIFICATION_WINDOW_MILLIS"))
        assertFalse(verificationFactory.contains("endpointToken"))
        assertFalse(verificationFactory.contains("BluetoothDevice"))

        val scan = source.substring(
            source.indexOf("private inner class PlatformScanLease"),
            source.indexOf("private inner class PlatformGattLease"),
        )
        assertFalse(scan.contains("setServiceData("))
        assertTrue(scan.contains("FactoryResetReceiptAdvertisementCodec.decode"))
        assertTrue(scan.contains("observedResetReceipt == expectedResetReceipt"))
        assertTrue(scan.contains("BleScanEvent.FactoryResetReceiptObserved"))
        assertTrue(scan.contains("if (purpose == ScanPurpose.FACTORY_RESET_VERIFICATION)"))
        assertFalse(scan.contains("result.device == exactDevice"))
        assertFalse(scan.contains("exactDevice"))

        val cleanup = source.substring(
            source.indexOf("override fun completeFactoryResetVerification"),
            source.indexOf("override fun createConnection"),
        )
        assertTrue(cleanup.contains("verifiedResetReceipt != receipt"))
        assertTrue(cleanup.contains("resetReceiptStore.completeVerified(receipt)"))
        assertTrue(cleanup.contains("FactoryResetLocalCleanupResult.SYSTEM_BOND_REMAINS"))

        val persistence = source.substring(
            source.indexOf("internal class AndroidFactoryResetReceiptStore"),
            source.indexOf("object AndroidBlePermissionContract"),
        )
        assertTrue(persistence.contains("ANDROID_FACTORY_RESET_RECEIPT_TTL_MILLIS"))
        assertTrue(persistence.contains("receipt_bits"))
        assertTrue(persistence.contains("issued_at_epoch_millis"))
        assertTrue(persistence.contains("expires_at_epoch_millis"))
        assertTrue(persistence.contains("now >= issuedAt"))
        assertTrue(persistence.contains("expiry - issuedAt == ANDROID_FACTORY_RESET_RECEIPT_TTL_MILLIS"))
        assertFalse(persistence.contains("endpointToken"))
        assertFalse(persistence.contains("BluetoothDevice"))
        assertFalse(persistence.contains("address"))
        assertFalse(source.contains("removeBond("))
        assertFalse(source.contains("device.address"))
    }

    @Test
    fun platformScanIsUnfilteredBoundedSingleOwnerAndAlwaysCleansUp() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val factories = source.substring(
            source.indexOf("override fun createScan"),
            source.indexOf("override fun completeFactoryResetVerification"),
        )
        assertTrue(factories.contains("activeScan != null || activeGatt != null"))
        assertTrue(factories.contains("also { activeScan = it }"))

        val scan = source.substring(
            source.indexOf("private inner class PlatformScanLease"),
            source.indexOf("private inner class PlatformGattLease"),
        )
        assertTrue(scan.contains("private var platformRegistered = false"))
        assertTrue(scan.contains("scanner.startScan(null, settings, callback)"))
        assertTrue(scan.contains("mainHandler.postDelayed(timeout, timeoutMillis)"))
        assertTrue(scan.contains("platformRegistered && activeScan === this"))
        assertTrue(scan.contains("if (platformRegistered && operationAllowed(AndroidBlePlatformOperation.STOP_SCAN))"))
        assertTrue(scan.contains("mainHandler.removeCallbacks(timeout)"))
        assertTrue(scan.contains("stopScan(callback)"))
        assertTrue(scan.contains("platformRegistered = false"))
        assertTrue(scan.contains("if (activeScan === this) activeScan = null"))
        assertTrue(scan.contains("if (leaseClosed) return"))

        val emptyReturningOwner = scan.substring(
            scan.indexOf("if (purpose == ScanPurpose.RETURNING_OWNER && bondedDevicesAtStart.isEmpty())"),
            scan.indexOf("val scanner ="),
        )
        assertFalse(emptyReturningOwner.contains("platformRegistered = true"))
        val failure = scan.substring(
            scan.indexOf("override fun onScanFailed"),
            scan.indexOf("override fun start()"),
        )
        assertTrue(failure.indexOf("closePlatform()") < failure.indexOf("observer(BleScanEvent.Failed"))
        val completion = scan.substring(scan.indexOf("private fun finish()"))
        assertTrue(completion.indexOf("closePlatform()") < completion.indexOf("observer(BleScanEvent.Complete)"))
    }

    @Test
    fun profileReadyIsDeferredOnceAndBoundToTheExactLiveGattLease() {
        val source = projectFile(
            "src/main/kotlin/io/github/nbjelanovic/otclient/AndroidBluetoothGattFacade.kt",
        ).readText()
        val gattLeaseStart = source.indexOf("private inner class PlatformGattLease")
        val runnableStart = source.indexOf("private val profileReadyRunnable", gattLeaseStart)
        val runnable = source.substring(
            runnableStart,
            source.indexOf("private var leaseClosed", runnableStart),
        )
        assertTrue(runnable.contains("val expectedGatt = queuedProfileReadyGatt"))
        assertTrue(runnable.contains("profileReadyGate.deliver()"))
        assertTrue(runnable.contains("expectedGatt == null || !owns(expectedGatt)"))
        assertTrue(runnable.contains("observer(BleGattEvent.ProfileReady)"))

        val discovery = source.substring(
            source.indexOf("private fun handleServicesDiscovered", gattLeaseStart),
            source.indexOf("private fun handleProtocolInfoRead", gattLeaseStart),
        )
        val duplicateGuard = discovery.indexOf("profileReadyGate.hasStarted()")
        assertTrue(duplicateGuard >= 0)
        assertTrue(duplicateGuard < discovery.indexOf("val profileAccepted = status == BluetoothGatt.GATT_SUCCESS"))
        assertTrue(duplicateGuard < discovery.indexOf("AndroidGattProfilePolicy.accepts(profile)"))
        assertTrue(duplicateGuard < discovery.indexOf("operations.acceptProfile()"))
        assertTrue(discovery.contains("if (!mainHandler.post(profileReadyRunnable))"))
        assertFalse(discovery.contains("postToMain { observer(BleGattEvent.ProfileReady)"))
        assertFalse(discovery.contains("observer(BleGattEvent.ProfileReady)"))

        val postRejection = discovery.substring(discovery.indexOf("if (!mainHandler.post(profileReadyRunnable))"))
        assertTrue(postRejection.contains("profileReadyGate.rejectPost()"))
        assertTrue(postRejection.contains("fail(BleGattFailure.PLATFORM_FAILURE)"))

        val closeStart = source.indexOf("override fun close()", gattLeaseStart)
        val close = source.substring(closeStart, source.indexOf("private fun handleConnectionState", closeStart))
        assertTrue(close.contains("mainHandler.removeCallbacks(profileReadyRunnable)"))
        assertTrue(close.contains("queuedProfileReadyGatt = null"))
        assertTrue(close.contains("profileReadyGate.close()"))
    }

    private fun projectFile(path: String): File {
        val direct = File(path)
        if (direct.isFile) return direct
        val fromAndroid = File("app", path)
        require(fromAndroid.isFile) { "Required Android source file is missing: $path" }
        return fromAndroid
    }

    private fun projectDirectory(path: String): File {
        val direct = File(path)
        if (direct.isDirectory) return direct
        val fromAndroid = File("app", path)
        require(fromAndroid.isDirectory) { "Required Android source directory is missing: $path" }
        return fromAndroid
    }
}
