package io.github.nbjelanovic.otclient

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.AtomicFile
import java.io.FileNotFoundException
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * I-236: the chats outside a group contain private message text. Like the paired-device outbox
 * ([AndroidV1TextOutboxStorage]) they are saved outside Android backups, encrypted under an app key of their own.
 */
internal class AndroidV1DirectChatStorage(context: Context) : V1DirectChatStorage {
    private val file = AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))

    override fun load(): V1DirectChatSnapshot? = synchronized(fileLock) {
        try {
            val bytes = readFile()
            if (bytes.size !in MIN_FILE_BYTES..MAX_FILE_BYTES || bytes[0] != FILE_VERSION) {
                return@synchronized null
            }
            val key = key(create = false) ?: return@synchronized null
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(TAG_BITS, bytes, 1, IV_BYTES))
            cipher.updateAAD(byteArrayOf(FILE_VERSION))
            V1DirectChatSnapshotCodec.decode(cipher.doFinal(bytes, 1 + IV_BYTES, bytes.size - 1 - IV_BYTES))
        } catch (_: FileNotFoundException) {
            if (fileExists()) null else V1DirectChatSnapshot()
        } catch (_: Exception) {
            null
        }
    }

    override fun save(snapshot: V1DirectChatSnapshot): Boolean = synchronized(fileLock) {
        val cleartext = V1DirectChatSnapshotCodec.encode(snapshot) ?: return@synchronized false
        try {
            // A file that can no longer be read (its key is gone) is replaced, so new texts are kept again.
            val key = key(create = true) ?: return@synchronized false
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.ENCRYPT_MODE, key)
            if (cipher.iv.size != IV_BYTES) return@synchronized false
            cipher.updateAAD(byteArrayOf(FILE_VERSION))
            val bytes = byteArrayOf(FILE_VERSION) + cipher.iv + cipher.doFinal(cleartext)
            val output = file.startWrite()
            try {
                output.write(bytes)
                output.fd.sync()
                file.finishWrite(output)
            } catch (failure: Exception) {
                file.failWrite(output)
                throw failure
            }
            // AtomicFile.finishWrite can return after a failed rename, so verify the stored bytes.
            readFile().contentEquals(bytes)
        } catch (_: Exception) {
            false
        } finally {
            cleartext.fill(0)
        }
    }

    private fun readFile(): ByteArray = file.openRead().use { input ->
        val bytes = ByteArray(MAX_FILE_BYTES + 1)
        var used = 0
        while (used < bytes.size) {
            val count = input.read(bytes, used, bytes.size - used)
            if (count < 0) break
            used += count
        }
        bytes.copyOf(used)
    }

    private fun fileExists(): Boolean {
        val base = file.baseFile
        val parent = base.parentFile ?: return true
        return !parent.isDirectory || base.exists() ||
            parent.resolve("$FILE_NAME.new").exists() || parent.resolve("$FILE_NAME.bak").exists()
    }

    private fun key(create: Boolean): SecretKey? {
        val store = KeyStore.getInstance(KEYSTORE).apply { load(null) }
        if (store.containsAlias(KEY_ALIAS)) return store.getKey(KEY_ALIAS, null) as? SecretKey
        if (!create) return null
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE).run {
            init(KeyGenParameterSpec.Builder(KEY_ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setKeySize(256)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .build())
            generateKey()
        }
    }

    private companion object {
        const val FILE_NAME = "v1-direct-chats.bin"
        const val KEY_ALIAS = "v1-direct-chats"
        const val KEYSTORE = "AndroidKeyStore"
        const val TRANSFORMATION = "AES/GCM/NoPadding"
        const val FILE_VERSION: Byte = 1
        const val IV_BYTES = 12
        const val TAG_BITS = 128
        const val MIN_FILE_BYTES = 1 + IV_BYTES + TAG_BITS / 8
        const val MAX_FILE_BYTES = MIN_FILE_BYTES + V1DirectChatSnapshotCodec.MAX_BYTES
        val fileLock = Any()
    }
}
