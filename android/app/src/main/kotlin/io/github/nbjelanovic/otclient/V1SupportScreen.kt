package io.github.nbjelanovic.otclient

import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Where testers send problem reports (D-220). */
internal const val V1_SUPPORT_EMAIL = "admin@limitedunderground.com"

internal const val V1_PROBLEM_REPORT_FILE_NAME = "MeshTrail-problem-report.txt"

/**
 * Help & support (D-221 Q-9, requirement 9): short help, versions, the last connection code, and
 * one problem report that carries the support report and the operation log as .txt files.
 */
@Composable
internal fun V1SupportScreen(
    snapshot: V1SafeDiagnosticSnapshot,
    modifier: Modifier = Modifier,
    deviceReading: BleDeviceParameterReading? = null,
    connectionCode: String? = null,
    /** Visual Batch 2 item 2.10 (D-349): the back arrow on the heading line; null shows the heading alone. */
    onBack: (() -> Unit)? = null,
    /** D-352: what the version check found on this link; null when no device is connected. */
    compatibility: V1DeviceCompatibility? = null,
    /** I-640: starts the practice. */
    onPractice: (() -> Unit)? = null,
) {
    val context = LocalContext.current
    val logger = remember(context) { MeshTrailOperationLogging.from(context) }
    val scope = rememberCoroutineScope()
    var problemNote by rememberSaveable { mutableStateOf("") }
    var readingsVisible by rememberSaveable { mutableStateOf(false) }
    var reportVisible by rememberSaveable { mutableStateOf(false) }
    var pendingSaveText by rememberSaveable { mutableStateOf<String?>(null) }
    var statusMessage by rememberSaveable { mutableStateOf<String?>(null) }
    var preparing by remember { mutableStateOf(false) }
    val report = remember(snapshot, problemNote) {
        V1SupportReportGenerator.create(snapshot, problemNote)
    }
    val saveLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument(V1_SUPPORT_REPORT_MIME_TYPE),
    ) { destination ->
        val text = pendingSaveText
        pendingSaveText = null
        if (destination != null && text != null) {
            preparing = true
            scope.launch {
                try {
                    val saved = withContext(Dispatchers.IO) { saveV1TextDocument(context, destination, text) }
                    statusMessage = context.getString(if (saved) R.string.support_saved else R.string.support_save_failed)
                } finally {
                    preparing = false
                }
            }
        }
    }

    /** Reads the operation log off the main thread; a missing log does not stop the report. */
    fun withLog(onReady: (V1SupportReport, V1SupportReport?) -> Unit) {
        val current = report ?: return
        if (preparing || pendingSaveText != null) return
        preparing = true
        statusMessage = null
        scope.launch {
            try {
                val log = logger.exportText()?.let(::meshTrailLogAttachment)
                onReady(current, log)
            } finally {
                preparing = false
            }
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        val title = stringResource(R.string.support_title)
        if (onBack != null) V1PageHeader(title, stringResource(R.string.back_label_device), onBack)
        else Text(title, style = MaterialTheme.typography.headlineMedium,
            modifier = Modifier.semantics { heading() })
        if (onPractice != null) V1SettingsCard(stringResource(R.string.practice_title)) {
            Text(stringResource(R.string.practice_help))
            OutlinedButton(onClick = onPractice, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.practice_start)) }
        }
        V1SettingsCard(stringResource(R.string.support_pairing_title)) {
            Text(androidSystemPairingInstructions(DeviceAuthorizationPurpose.AUTHORIZE_THIS_PHONE).beforeActionBody)
        }
        // D-358: the strip as it is now (needle, phone and device with the signal, then the device's readings).
        V1SettingsCard(stringResource(R.string.support_strip_title)) { Text(stringResource(R.string.support_strip_help)) }
        V1SettingsCard(stringResource(R.string.support_lost_phone_title)) { Text(LOST_PHONE_RECOVERY_PUBLIC_TEXT) }
        V1SettingsCard(stringResource(R.string.support_versions_title)) {
            Text(stringResource(R.string.support_app_version, snapshot.appVersion.value))
            Text(stringResource(R.string.support_device_software, snapshot.firmwareVersion.value))
            // D-352: the protocol steps the version check compares.
            Text(stringResource(R.string.version_app_step, io.github.nbjelanovic.otprotocol.CompanionCompatibilityCodec.APP_STEP))
            if (compatibility != null && compatibility.verdict != V1CompatibilityVerdict.CHECKING) {
                Text(compatibility.deviceStep?.let { stringResource(R.string.version_device_step, it) }
                    ?: stringResource(R.string.version_device_step_unknown))
            }
            connectionCode?.let { Text(stringResource(R.string.support_last_code, it)) }
        }

        Text(stringResource(R.string.support_report_title), style = MaterialTheme.typography.titleLarge,
            modifier = Modifier.semantics { heading() })
        Text(stringResource(R.string.support_report_intro))
        OutlinedTextField(
            value = problemNote,
            onValueChange = { value ->
                if (value.length <= V1_SUPPORT_NOTE_MAX_CHARS &&
                    value.none { it.isISOControl() && it != '\n' && it != '\t' }
                ) {
                    problemNote = value
                    statusMessage = null
                }
            },
            modifier = Modifier.fillMaxWidth(),
            label = { Text(stringResource(R.string.support_note_label)) },
            supportingText = { Text("${problemNote.length} / $V1_SUPPORT_NOTE_MAX_CHARS") },
            minLines = 3,
            maxLines = 8,
        )
        if (report == null) Text(stringResource(R.string.support_report_invalid))
        Button(
            enabled = report != null && !preparing && pendingSaveText == null,
            modifier = Modifier.fillMaxWidth(),
            onClick = {
                withLog { current, log ->
                    val result = shareV1TextAttachments(
                        context,
                        listOfNotNull(current, log),
                        subject = context.getString(R.string.support_send_subject),
                        chooserTitle = context.getString(R.string.support_send_chooser),
                        recipient = V1_SUPPORT_EMAIL,
                        displayNames = listOf(null, log?.fileName),
                    )
                    statusMessage = when (result) {
                        V1TextShareResult.OPENED ->
                            context.getString(R.string.support_send_opened, V1_SUPPORT_EMAIL) +
                                if (log == null) "\n" + context.getString(R.string.support_log_missing) else ""
                        V1TextShareResult.AT_CAPACITY -> context.getString(R.string.support_send_at_capacity)
                        V1TextShareResult.FAILED -> context.getString(R.string.support_send_failed)
                    }
                }
            },
        ) { Text(stringResource(R.string.support_send_button)) }
        OutlinedButton(
            enabled = report != null && !preparing && pendingSaveText == null,
            modifier = Modifier.fillMaxWidth(),
            onClick = {
                withLog { current, log ->
                    // The saved file is for support, in English like the report itself.
                    pendingSaveText = current.text +
                        "\n[Operation log]\n" + (log?.text ?: "The operation log couldn't be added.\n")
                    if (runCatching { saveLauncher.launch(V1_PROBLEM_REPORT_FILE_NAME) }.isFailure) {
                        pendingSaveText = null
                        statusMessage = context.getString(R.string.support_picker_failed)
                    }
                }
            },
        ) { Text(stringResource(R.string.support_save_button)) }
        Text(stringResource(R.string.support_save_note),
            style = MaterialTheme.typography.bodySmall)
        statusMessage?.let { Text(it) }
        TextButton(onClick = { reportVisible = !reportVisible }) {
            Text(stringResource(if (reportVisible) R.string.support_hide_sent else R.string.support_show_sent))
        }
        if (reportVisible) {
            SelectionContainer {
                Text(report?.text ?: stringResource(R.string.support_report_invalid),
                    style = MaterialTheme.typography.bodySmall)
            }
        }
        if (deviceReading != null) {
            TextButton(onClick = { readingsVisible = !readingsVisible }) {
                Text(stringResource(if (readingsVisible) R.string.support_hide_readings else R.string.support_show_readings))
            }
            if (readingsVisible) {
                val readings = remember(deviceReading) { meshTrailParameterEntries(deviceReading.snapshot) }
                for ((kind, values) in readings) {
                    Text(kind.label + "\n" + values)
                }
            }
        }
    }
}

internal fun saveV1TextDocument(context: Context, destination: Uri, text: String): Boolean = runCatching {
    val output = requireNotNull(context.contentResolver.openOutputStream(destination, "wt"))
    output.bufferedWriter(Charsets.UTF_8).use { it.write(text) }
}.isSuccess

internal fun shareSupportReport(
    context: Context,
    report: V1SupportReport,
): String = when (shareV1TextAttachment(
    context, report, subject = context.getString(R.string.support_share_subject),
    chooserTitle = context.getString(R.string.support_share_chooser),
)) {
    V1TextShareResult.OPENED -> context.getString(R.string.support_share_opened)
    V1TextShareResult.AT_CAPACITY -> context.getString(R.string.support_share_at_capacity)
    V1TextShareResult.FAILED -> context.getString(R.string.support_share_failed)
}

internal enum class V1TextShareResult { OPENED, AT_CAPACITY, FAILED }

internal fun shareV1TextAttachment(
    context: Context,
    report: V1SupportReport,
    subject: String,
    chooserTitle: String,
    displayName: String? = null,
): V1TextShareResult = shareV1TextAttachments(
    context, listOf(report), subject, chooserTitle, displayNames = listOf(displayName),
)

/**
 * Offers one or more text files to Android's share sheet, optionally addressed to [recipient].
 * The files live in the bounded, reviewed support cache (at most eight recent files).
 */
internal fun shareV1TextAttachments(
    context: Context,
    reports: List<V1SupportReport>,
    subject: String,
    chooserTitle: String,
    recipient: String? = null,
    displayNames: List<String?> = emptyList(),
): V1TextShareResult = runCatching {
    require(reports.isNotEmpty())
    val directory = File(context.cacheDir, "support-reports").apply {
        check(isDirectory || mkdirs())
    }
    val existingFiles = requireNotNull(directory.listFiles())
    val plan = V1SupportShareRetentionPolicy.plan(
        entries = existingFiles.map {
            V1SupportCachedReport(it.name, it.lastModified(), it.isFile)
        },
        nowEpochMillis = System.currentTimeMillis(),
        newFiles = reports.size,
    )
    val expiredNames = when (plan) {
        is V1SupportShareRetentionPlan.CapacityReached -> plan.expiredNames
        is V1SupportShareRetentionPlan.UnsafeDirectoryEntry -> error("Unsafe support cache state")
        is V1SupportShareRetentionPlan.Accepted -> plan.expiredNames
    }
    expiredNames.forEach { name -> check(File(directory, name).delete()) }
    if (plan is V1SupportShareRetentionPlan.CapacityReached) return@runCatching V1TextShareResult.AT_CAPACITY

    val created = mutableListOf<File>()
    var handoffAttempted = false
    try {
        val authority = "${context.packageName}.support-files"
        val uris = reports.mapIndexed { index, report ->
            val reportFile = File.createTempFile(
                V1_SUPPORT_SHARED_REPORT_PREFIX,
                V1_SUPPORT_SHARED_REPORT_SUFFIX,
                directory,
            )
            created += reportFile
            reportFile.writeText(report.text, Charsets.UTF_8)
            val displayName = displayNames.getOrNull(index)
            if (displayName == null) {
                FileProvider.getUriForFile(context, authority, reportFile)
            } else {
                FileProvider.getUriForFile(context, authority, reportFile, displayName)
            }
        }
        val sendIntent = (if (uris.size == 1) {
            Intent(Intent.ACTION_SEND).apply { putExtra(Intent.EXTRA_STREAM, uris.single()) }
        } else {
            Intent(Intent.ACTION_SEND_MULTIPLE).apply { putParcelableArrayListExtra(Intent.EXTRA_STREAM, ArrayList(uris)) }
        }).apply {
            type = reports.first().mimeType
            putExtra(Intent.EXTRA_SUBJECT, subject)
            recipient?.let { putExtra(Intent.EXTRA_EMAIL, arrayOf(it)) }
            clipData = ClipData.newUri(context.contentResolver, reports.first().fileName, uris.first()).also { clip ->
                uris.drop(1).forEach { clip.addItem(ClipData.Item(it)) }
            }
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        val chooser = Intent.createChooser(sendIntent, chooserTitle)
        // Dispatch may succeed before startActivity throws; retain those files on uncertainty.
        handoffAttempted = true
        context.startActivity(chooser)
        V1TextShareResult.OPENED
    } finally {
        // Only these newly created, never-offered files are eligible for failure cleanup.
        if (!handoffAttempted) created.forEach { runCatching { it.delete() } }
    }
}.getOrDefault(V1TextShareResult.FAILED)
