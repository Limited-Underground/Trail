package io.github.nbjelanovic.otclient

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.Binder
import android.os.Build
import android.os.IBinder
import android.os.Looper
import androidx.annotation.RequiresApi
import java.util.concurrent.atomic.AtomicLong

class TrailConnectedDeviceService : Service() {
    private val binder = LocalBinder()
    private var owner: ConnectedDeviceSessionOwner? = null
    private var foregroundStarted = false
    /** D-287: the device shares and has no GPS fix, so this phone's GPS runs for it (location type added). */
    private var phoneLocationWanted = false
    private var destroyed = false
    private var lastStartId = 0

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        assertMainThread()
        lastStartId = startId
        if (intent?.action != ACTION_START_FROM_VISIBLE_USER &&
            intent?.action != ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION
        ) {
            stopSelfResult(startId)
            return START_NOT_STICKY
        }
        if (foregroundStarted) return START_NOT_STICKY
        if (!nearbyPermissionsGranted()) {
            stopSelfResult(startId)
            return START_NOT_STICKY
        }
        if (!promoteToForeground()) {
            stopSelfResult(startId)
            return START_NOT_STICKY
        }
        // D-257: the restart restore runs only while the person's saved switch is still On. Checked after
        // the promotion: a switch turned Off between the boot receiver and here must not stop the service
        // before startForeground, which Android punishes by crashing the app. (Revoking a permission ends
        // the app's process, so the permission check above has no such window.)
        if (intent?.action == ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION &&
            !AndroidBackgroundConnectionChoice(this).load()
        ) {
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelfResult(startId)
            return START_NOT_STICKY
        }
        foregroundStarted = true
        // D-287: the location type joins once promoted, if this phone's GPS already runs for the device.
        if (phoneLocationWanted) updateForegroundType()
        // An explicit start can arrive while a foreground-only owner is already bound.
        // Promote the service in that case and keep the same owner.
        val existingOwner = owner
        if (!activateOwner(requireReturningBond = false)) {
            foregroundStarted = false
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelfResult(startId)
        } else if (existingOwner != null) {
            binder.publishCurrentState()
        }
        return START_NOT_STICKY
    }

    private fun activateOwner(requireReturningBond: Boolean): Boolean {
        assertMainThread()
        if (destroyed || !nearbyPermissionsGranted()) return false
        if (owner != null) return true
        val generation = nextServiceGeneration() ?: return false
        val created = try {
            createOwner(generation, requireReturningBond)
        } catch (_: RuntimeException) {
            null
        } ?: return false
        owner = created
        binder.attach(created)
        return true
    }

    /**
     * I-208: background connection off while connected. The service leaves the foreground and keeps
     * the same owner (and the link) while the app's screen is bound; [onUnbind] then stops it. It is
     * not stopped here: a screen attached with a non-creating bind would not keep it alive.
     */
    private fun leaveForeground(): Boolean {
        assertMainThread()
        if (destroyed || !foregroundStarted || owner == null) return false
        foregroundStarted = false
        stopForeground(STOP_FOREGROUND_REMOVE)
        binder.publishCurrentState()
        return true
    }

    override fun onBind(intent: Intent?): IBinder = binder

    /** The last screen left. Without background connection nothing should keep the owner. */
    override fun onUnbind(intent: Intent?): Boolean {
        assertMainThread()
        // Only the latest start: a newer start still on its way is not cancelled.
        if (!foregroundStarted && lastStartId != 0) stopSelfResult(lastStartId)
        return true
    }

    override fun onRebind(intent: Intent?) = Unit

    override fun onDestroy() {
        assertMainThread()
        if (!destroyed) {
            destroyed = true
            try {
                binder.attach(null)
                val current = owner
                owner = null
                try {
                    current?.close()
                } catch (_: Exception) {
                    // Ownership is invalidated before cleanup; Android service teardown continues.
                }
            } finally {
                if (foregroundStarted) stopForeground(STOP_FOREGROUND_REMOVE)
            }
        }
        super.onDestroy()
    }

    private fun createOwner(generation: Long, requireReturningBond: Boolean): ConnectedDeviceSessionOwner? {
        val facade = AndroidBluetoothGattFacade(applicationContext)
        var controller: TrailAppController? = null
        return try {
            if (requireReturningBond && !facade.canLookForReturningOwner()) {
                facade.close()
                return null
            }
            val scheduler = AndroidMainThreadBleRuntimeScheduler()
            val confirmationClock = { android.os.SystemClock.elapsedRealtime() }
            val evaluationConfirmation = application is EvaluationGroupConfirmationOptIn
            val operationLog = MeshTrailOperationLogging.from(applicationContext)
            val groupNames = AndroidV1GroupNames(applicationContext)
            val runtime = BleCompanionRuntime(
                facade = facade,
                scheduler = scheduler,
                threadVerifier = AndroidMainThreadBleRuntimeVerifier(),
                evaluationConfirmationEnabled = evaluationConfirmation,
                confirmationClockMillis = confirmationClock,
                bluetoothRecoveryObserver = operationLog::recordBluetoothRecovery,
                deviceParameterObserver = operationLog::recordDeviceParameters,
                benchTextRecord = applicationContext.readF7BenchRecord(),
                // Retry the saved board by itself while the app is on screen (no force-stop needed).
                savedBoardAutoRetry = true,
                // I-209: the group conversation outlives this owner (background connection off).
                groupChatStore = V1GroupChatStore.process,
                // Task 6: chats outside a group outlive this owner the same way.
                directChatStore = V1DirectChatStore.process,
                // D-309 (I-249): Device > Disconnect lasts until the person asks to connect.
                stayDisconnected = AndroidStayDisconnectedChoice(applicationContext),
                // I-501: without a record of its own the app asks the device whether it runs the group.
                groupAdministratorKnown = { groupNames.administrator(it) != null },
                // I-542: the group chat names senders while the device is not connected too.
                groupMembersRead = groupNames::keepMembers,
                groupMembersKnown = groupNames::members,
                // I-583: an old group's chat keeps the group's own name.
                groupNameRead = groupNames::keepName,
                // D-426: chats with a group's server, in a build that has them.
                serverChatStore = V1ServerChatStore.process.takeIf { BuildConfig.SERVER_DIRECT },
                // D-398: a request to join outlives a short Bluetooth drop.
                groupNearbyStore = V1GroupNearbyStore.process,
            ).apply {
                // Task 3 (D-221 Q-8): one notification per newly received message or status.
                val notifications = AndroidV1MessageNotifications(applicationContext)
                attachTextOutbox(AndroidV1TextOutboxStorage(applicationContext), notifications::show)
                // Task 5: one notification per received group text, named with the phone's group names.
                attachGroupChat { message -> notifications.showGroup(message, boardGroupState(), groupNames) }
                // Task 6: one notification per text received in a chat outside a group.
                attachDirectChat { chat, message -> notifications.showDirect(chat, message) }
                attachServerChat { groupId, message -> notifications.showServer(groupId, message, boardGroupState(), groupNames) }
                // D-398: someone asks to join a group this device administers.
                V1GroupNearbyStore.process.shown = { card -> notifications.showGroupRequest(card, boardGroupState(), groupNames) }
                V1GroupNearbyStore.process.gone = notifications::clearGroupRequest
                // I-415: a chat request the device holds also comes as a notification ("chat popup").
                V1DirectChatStore.process.requests.shown = notifications::showRequest
                V1DirectChatStore.process.requests.gone = notifications::clearRequest
                // D-271: the phone's contact memory (Known in Add a person), kept on this phone.
                // I-305 (audit A-10): the elapsed clock that keeps running while the phone sleeps.
                V1DirectChatStore.process.elapsedMillis = android.os.SystemClock::elapsedRealtime
                V1DirectChatStore.process.contacts.attach(AndroidV1ContactStorage(applicationContext))
                // D-333 (I-380): a Stop sharing that waits for the device is kept across an app or phone restart.
                V1PendingStops.attach(AndroidV1PendingStopStorage(applicationContext))
                // D-346 (I-431): whom this phone shares its location with, so a new chat with them shares again.
                V1RememberedSharing.attach(AndroidV1RememberedSharingStorage(applicationContext))
                // I-236: chats outside a group (history and texts not collected yet) are kept across an app restart.
                V1DirectChatStore.process.model.attach(AndroidV1DirectChatStorage(applicationContext))
                // I-504: group conversations are kept across an app restart too.
                V1PhoneStores.openGroups(V1GroupChatStore.process, applicationContext)
                // I-583: a deleted chat leaves no notification that would open it.
                V1GroupChatStore.process.deletedChat = { group -> notifications.clear(V1ConversationKey.Group(group)) }
                if (BuildConfig.SERVER_DIRECT) V1ServerChatStore.process.attach(AndroidV1ServerChatStorage(applicationContext))
                // I-331: a group message turned away is logged by the check's name (never its text).
                V1GroupChatStore.process.sendRefused = operationLog::recordGroupSendRefused
                // I-504: what became of each group text the board offered (step, serial, number; never the text).
                V1GroupChatStore.process.readStep = operationLog::recordGroupRead
                // I-330: a chat message turned away is logged by the check's name (never its text).
                V1DirectChatStore.process.sendRefused = operationLog::recordChatSendRefused
                // OT-0664: test builds also log and report how each text goes; a release has no trace.
                attachTextTrace(applicationContext, operationLog::recordTextState)
                // I-453: a device action (such as a pairing request) turned away is logged by the check's name.
                V1ActionRefusals.logged = operationLog::recordActionRefused
                // I-373: the steps of a chat started again, by name only.
                V1DirectChatStore.process.people.step = operationLog::recordChatRestart
                // D-287: this phone's GPS for the device while it shares and has no fix of its own.
                attachPhoneLocation(AndroidV1PhoneFixSource(applicationContext)) { wanted ->
                    phoneLocationWanted = wanted
                    if (foregroundStarted) updateForegroundType()
                }
                // D-295: once the device forgot a contact (Remove), its nickname and mutes go too.
                V1DirectChatStore.process.contactRemoved = { peer -> V1ContactPrefsStore.process(applicationContext).forget(peer) }
                // D-423: a changed name is compared with the person's nicknames too.
                V1DirectChatStore.process.nickname = { peer -> V1ContactPrefsStore.process(applicationContext).nickname(peer) }
                // D-295: a chat started again from the other side is set up without asking.
                V1DirectChatStore.process.startReads = true
            }
            val createdController = TrailAppController(
                localController = CompanionAppController(UnavailableProductionLocalTransport),
                bluetoothRuntime = runtime,
                permissionReader = AndroidNearbyDevicesPermissionReader(applicationContext),
                authorizationClient = RuntimeDeviceAuthorizationClaimClient(runtime),
                authorizationScheduler = scheduler,
                bluetoothFacadeCloseable = facade,
                groupConfirmationAdapter = if (evaluationConfirmation) RuntimeV1GroupConfirmationAdapter(runtime)
                    else DisabledV1GroupConfirmationAdapter,
                groupConfirmationClock = confirmationClock,
            )
            controller = createdController
            val observation = runCatching {
                (application as? ConnectedDeviceSessionObservationProvider)?.createObservation(generation)
            }.getOrNull()
            val logObservation = operationLog.serviceObservation(observation)
            ConnectedDeviceSessionOwner(generation, createdController, logObservation)
        } catch (error: RuntimeException) {
            try {
                if (controller != null) controller.close() else facade.close()
            } catch (_: Exception) {
                // The service cannot retain a partially constructed Bluetooth authority.
            }
            throw error
        }
    }

    private fun promoteToForeground(): Boolean = try {
        createNotificationChannel()
        val notification = buildNotification()
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(
                NOTIFICATION_ID,
                notification,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE,
            )
        } else {
            startForeground(NOTIFICATION_ID, notification)
        }
        true
    } catch (_: SecurityException) {
        false
    } catch (_: IllegalArgumentException) {
        false
    } catch (_: IllegalStateException) {
        false
    }

    /**
     * D-287: the location type is added only while this phone's GPS runs for the device and Android allows it (precise
     * location granted; "Allow all the time" when the app is not on screen). Otherwise the connected-device type alone.
     */
    @RequiresApi(29)
    private fun foregroundTypes(): Int {
        val connected = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        if (!phoneLocationWanted ||
            checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) return connected
        return connected or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
    }

    /** Adds or drops the location type on the running foreground service; a refusal keeps the connected-device type. */
    private fun updateForegroundType() {
        if (destroyed || !foregroundStarted || Build.VERSION.SDK_INT < 29) return
        val notification = runCatching { buildNotification() }.getOrNull() ?: return
        val types = foregroundTypes()
        updateForegroundType(notification, types)
    }

    @RequiresApi(29)
    private fun updateForegroundType(notification: Notification, types: Int) {
        try {
            startForeground(NOTIFICATION_ID, notification, types)
        } catch (_: RuntimeException) {
            // Android refused the location type now (for example from the background without "Allow all the time").
            if (types != ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE) runCatching {
                startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
            }
        }
    }

    private fun createNotificationChannel() {
        val manager = getSystemService(NotificationManager::class.java)
        val channel = NotificationChannel(
            CONNECTED_DEVICE_NOTIFICATION_CHANNEL_ID,
            CONNECTED_DEVICE_NOTIFICATION_CHANNEL_NAME,
            NotificationManager.IMPORTANCE_LOW,
        ).apply {
            description = "Shows when MeshTrail is running in the background."
            setShowBadge(false)
        }
        manager.createNotificationChannel(channel)
    }

    private fun buildNotification(): Notification {
        // Resolve this installed variant's launcher (V1-Test has its own entry),
        // without referencing or including diagnostic code in production.
        val launcher = runCatching {
            packageManager.getLaunchIntentForPackage(packageName)?.component
        }.getOrNull()?.takeIf { it.packageName == packageName && it.className.isNotBlank() }
        val openApp = Intent(this, MainActivity::class.java).apply {
            // Keep the fallback explicit and local if launcher resolution is unavailable.
            if (launcher != null) component = launcher
            flags = Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP
        }
        val pendingIntent = PendingIntent.getActivity(
            this,
            0,
            openApp,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        return Notification.Builder(this, CONNECTED_DEVICE_NOTIFICATION_CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(CONNECTED_DEVICE_NOTIFICATION_TITLE)
            .setContentText(CONNECTED_DEVICE_NOTIFICATION_TEXT)
            .setContentIntent(pendingIntent)
            .setOngoing(true)
            .setCategory(Notification.CATEGORY_SERVICE)
            .setVisibility(Notification.VISIBILITY_PUBLIC)
            .build()
    }

    private fun nearbyPermissionsGranted(): Boolean =
        Build.VERSION.SDK_INT >= 31 &&
            checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED &&
            checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    private fun assertMainThread() {
        check(Looper.myLooper() == Looper.getMainLooper()) { "Connected-device service must run on main thread." }
    }

    inner class LocalBinder : Binder(), ConnectedDeviceSessionPort {
        private var attached: ConnectedDeviceSessionOwner? = null
        private var nextObserverToken = 0L
        private val observers = linkedMapOf<Long, (TrailAppUiState.BluetoothDevice) -> Unit>()
        private val ownerObservations = mutableMapOf<Long, ConnectedDeviceStateObservation>()

        internal fun attach(next: ConnectedDeviceSessionOwner?) {
            assertMainThread()
            ownerObservations.values.forEach { it.close() }
            ownerObservations.clear()
            attached = next
            observers.toList().forEach { (token, observer) ->
                val lease = next?.observe { observer(servicePresentation(it)) }
                if (lease != null) {
                    ownerObservations[token] = lease
                } else if (next == null) {
                    notifyObserver(token, observer, unavailableState())
                } else {
                    observers.remove(token)
                }
            }
        }

        override val generation: Long
            get() {
                assertMainThread()
                return attached?.generation ?: 0L
            }

        override val state: TrailAppUiState.BluetoothDevice
            get() {
                assertMainThread()
                return attached?.state?.let(::servicePresentation) ?: unavailableState()
            }

        override fun observe(
            observer: (TrailAppUiState.BluetoothDevice) -> Unit,
        ): ConnectedDeviceStateObservation? {
            assertMainThread()
            if (observers.size >= MAX_BINDER_OBSERVERS || nextObserverToken == Long.MAX_VALUE) return null
            nextObserverToken += 1
            val token = nextObserverToken
            observers[token] = observer
            val ownerObservation = attached?.observe { observer(servicePresentation(it)) }
            if (ownerObservation != null) {
                ownerObservations[token] = ownerObservation
            } else if (attached == null) {
                if (!notifyObserver(token, observer, unavailableState())) return null
            } else {
                observers.remove(token)
                return null
            }
            return ConnectedDeviceStateObservation {
                assertMainThread()
                observers.remove(token)
                ownerObservations.remove(token)?.close()
            }
        }

        override fun activateReturningOwner(): Boolean = activateOwner(requireReturningBond = true)
        override fun stopBackgroundConnection(): Boolean = leaveForeground()

        override fun refreshPermissionState() {
            assertMainThread()
            attached?.refreshPermissionState()
        }
        override fun scan() {
            assertMainThread()
            attached?.scan()
        }
        override fun refreshBluetoothPreflight() {
            assertMainThread()
            attached?.refreshBluetoothPreflight()
        }

        override fun retryDiscovery(): BluetoothRecoveryRefusal? {
            assertMainThread()
            val current = attached ?: return BluetoothRecoveryRefusal.OWNER_UNAVAILABLE
            return current.retryDiscovery()
        }
        override fun authorize(endpointToken: String) {
            assertMainThread()
            attached?.authorize(endpointToken)
        }
        override fun disconnect() {
            assertMainThread()
            attached?.disconnect()
        }
        override fun connectSavedDevice() {
            assertMainThread()
            attached?.connectSavedDevice()
        }
        override fun submitText(recipient: V1QuickStatusRecipient, text: String): Boolean {
            assertMainThread()
            return attached?.submitText(recipient, text) == true
        }
        override fun submitQuickStatus(recipient: V1QuickStatusRecipient, status: io.github.nbjelanovic.otprotocol.CompanionQuickStatus): Boolean {
            assertMainThread()
            return attached?.submitQuickStatus(recipient, status) == true
        }
        override fun submitAction(request: io.github.nbjelanovic.otprotocol.CompanionActionRequest): Boolean {
            assertMainThread()
            return attached?.submitAction(request) == true
        }
        override fun refreshGroupConfirmation(): Boolean {
            assertMainThread()
            return attached?.refreshGroupConfirmation() == true
        }
        override fun confirmGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
            assertMainThread()
            return attached?.confirmGroupConfirmation(offer) == true
        }
        override fun cancelGroupConfirmation(offer: V1GroupConfirmationOffer): Boolean {
            assertMainThread()
            return attached?.cancelGroupConfirmation(offer) == true
        }
        override fun readRadioRegion(): Boolean {
            assertMainThread()
            return attached?.readRadioRegion() == true
        }
        override fun writeRadioRegion(selectionId: Int): Boolean {
            assertMainThread()
            return attached?.writeRadioRegion(selectionId) == true
        }
        override fun submitGroupNearby(action: V1GroupNearbyAction): Boolean {
            assertMainThread()
            return attached?.submitGroupNearby(action) == true
        }
        override fun submitBoardGroupAction(action: V1BoardGroupAction): Boolean {
            assertMainThread()
            return attached?.submitBoardGroupAction(action) == true
        }
        override fun submitGroupText(groupId: ULong, text: String): Boolean {
            assertMainThread()
            return attached?.submitGroupText(groupId, text) == true
        }
        override fun submitGroupQueue(action: V1GroupQueueAction): Boolean {
            assertMainThread()
            return attached?.submitGroupQueue(action) == true
        }
        override fun deleteGroupChat(groupId: ULong): Boolean {
            assertMainThread()
            return attached?.deleteGroupChat(groupId) == true
        }
        override fun submitDirectAction(action: V1DirectAction): Boolean {
            assertMainThread()
            return attached?.submitDirectAction(action) == true
        }
        override fun submitServerChat(action: V1ServerChatAction): Boolean {
            assertMainThread()
            return attached?.submitServerChat(action) == true
        }
        override fun directLocationAuthority(chat: io.github.nbjelanovic.otprotocol.CompanionDirectBinding): V1GroupLocationAuthority? {
            assertMainThread()
            return attached?.directLocationAuthority(chat)
        }
        override fun groupLocationAuthority(group: V1BoardGroupSummary): V1GroupLocationAuthority? {
            assertMainThread()
            return attached?.groupLocationAuthority(group)
        }
        override fun readPublicProfile(): Boolean {
            assertMainThread()
            return attached?.readPublicProfile() == true
        }
        override fun writePublicProfile(name: String, visible: Boolean): Boolean {
            assertMainThread()
            return attached?.writePublicProfile(name,visible) == true
        }
        override fun savePersonName(name: String, visible: Boolean?): Boolean {
            assertMainThread()
            return attached?.savePersonName(name,visible) == true
        }
        override fun readDeviceName(): Boolean {
            assertMainThread()
            return attached?.readDeviceName() == true
        }
        override fun writeDeviceName(name: String): Boolean {
            assertMainThread()
            return attached?.writeDeviceName(name) == true
        }
        override fun synchronizeDisplayTime(): Boolean {
            assertMainThread()
            return attached?.synchronizeDisplayTime() == true
        }
        override fun setDiagnosticsActive(active: Boolean) {
            assertMainThread()
            attached?.setDiagnosticsActive(active)
        }
        override fun requestFactoryResetConfirmation(): Boolean {
            assertMainThread()
            return attached?.requestFactoryResetConfirmation() == true
        }
        override fun cancelFactoryResetConfirmation() {
            assertMainThread()
            attached?.cancelFactoryResetConfirmation()
        }
        override fun confirmFactoryReset(): Boolean {
            assertMainThread()
            return attached?.confirmFactoryReset() == true
        }
        override fun retryFactoryResetVerification(): Boolean {
            assertMainThread()
            return attached?.retryFactoryResetVerification() == true
        }

        private fun unavailableState() = TrailAppUiState.BluetoothDevice(
            runtimeState = BleRuntimeState.Inactive,
            permissionState = AndroidNearbyDevicesPermissionReader(applicationContext).current(),
            permissionRequestInFlight = false,
            permissionWasDenied = false,
            authorizationState = DeviceAuthorizationUiState.None,
            serviceState = ConnectedDeviceServiceUiState.STARTING,
        )

        internal fun publishCurrentState() {
            val current = state
            observers.toList().forEach { (token, observer) ->
                if (observers[token] === observer) notifyObserver(token, observer, current)
            }
        }

        private fun servicePresentation(state: TrailAppUiState.BluetoothDevice) =
            if (foregroundStarted) state else state.copy(serviceState = ConnectedDeviceServiceUiState.BOUND_ONLY)

        private fun notifyObserver(
            token: Long,
            observer: (TrailAppUiState.BluetoothDevice) -> Unit,
            state: TrailAppUiState.BluetoothDevice,
        ): Boolean = try {
            observer(state)
            true
        } catch (_: Exception) {
            observers.remove(token)
            ownerObservations.remove(token)?.close()
            false
        }
    }

    companion object {
        const val ACTION_START_FROM_VISIBLE_USER = "io.github.nbjelanovic.otclient.action.START_CONNECTED_DEVICE"
        /** D-257: sent only by [V1BackgroundConnectionBootReceiver] after a phone restart, saved switch On. */
        const val ACTION_RESTORE_SAVED_BACKGROUND_CONNECTION =
            "io.github.nbjelanovic.otclient.action.RESTORE_SAVED_BACKGROUND_CONNECTION"
        private const val NOTIFICATION_ID = 1701
        private const val MAX_BINDER_OBSERVERS = 4
        private val serviceGeneration = AtomicLong(0L)

        private fun nextServiceGeneration(): Long? {
            while (true) {
                val current = serviceGeneration.get()
                if (current == Long.MAX_VALUE) return null
                val next = current + 1L
                if (serviceGeneration.compareAndSet(current, next)) return next
            }
        }
    }
}
