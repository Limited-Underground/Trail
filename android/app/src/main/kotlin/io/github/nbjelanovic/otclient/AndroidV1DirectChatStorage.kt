package io.github.nbjelanovic.otclient

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyPermanentlyInvalidatedException
import android.security.keystore.KeyProperties
import android.util.AtomicFile
import java.io.FileNotFoundException
import java.security.KeyStore
import javax.crypto.AEADBadTagException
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

    /**
     * #467 review: three answers, never one null for all. No file: an empty snapshot. A file that can never be read
     * (wrong version or size, failed authentication, the key gone or invalidated, contents that don't decode):
     * Unreadable, and the caller sets it aside before writing. Any other error (Keystore, storage) is Failed: the
     * file may be fine, so the caller writes nothing over it until a later read works.
     */
    override fun load(): V1DirectChatLoad = synchronized(fileLock) {
        val bytes = try {
            readFile(file)
        } catch (_: FileNotFoundException) {
            // AtomicFile.openRead already put a backup back in place; a left-over ".new" is an unfinished first write.
            return@synchronized if (traces()) V1DirectChatLoad.Failed else V1DirectChatLoad.Found(V1DirectChatSnapshot())
        } catch (_: Exception) {
            return@synchronized V1DirectChatLoad.Failed
        }
        if (bytes.size !in MIN_FILE_BYTES..MAX_FILE_BYTES || bytes[0] != FILE_VERSION) {
            return@synchronized V1DirectChatLoad.Unreadable
        }
        try {
            // No key under the alias: nothing can ever read this file again.
            val key = key(create = false) ?: return@synchronized V1DirectChatLoad.Unreadable
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(TAG_BITS, bytes, 1, IV_BYTES))
            cipher.updateAAD(byteArrayOf(FILE_VERSION))
            val cleartext = cipher.doFinal(bytes, 1 + IV_BYTES, bytes.size - 1 - IV_BYTES)
            try {
                V1DirectChatSnapshotCodec.decode(cleartext)?.let { V1DirectChatLoad.Found(it) } ?: V1DirectChatLoad.Unreadable
            } finally {
                cleartext.fill(0)
            }
        } catch (_: AEADBadTagException) {
            V1DirectChatLoad.Unreadable
        } catch (_: KeyPermanentlyInvalidatedException) {
            V1DirectChatLoad.Unreadable
        } catch (_: Exception) {
            V1DirectChatLoad.Failed
        }
    }

    /**
     * #467 review: an unreadable file goes to [BAD_NAME] (one copy; an older one is replaced) before anything new is
     * written, so history that a later version or a support case might still read is not overwritten. The copy is
     * the file's bytes as they are: ciphertext, never decrypted.
     */
    override fun keepAside(): Boolean = synchronized(fileLock) {
        try {
            val raw = readFile(file)
            val bad = AtomicFile(file.baseFile.resolveSibling(BAD_NAME))
            // One copy: the older one goes first, so the write never depends on a rename over an existing file. The
            // unreadable file itself stays where it is until its copy is verified.
            bad.delete()
            val aside = bad.startWrite()
            try {
                aside.write(raw)
                aside.fd.sync()
                bad.finishWrite(aside)
            } catch (failure: Exception) {
                bad.failWrite(aside)
                throw failure
            }
            if (!readFile(bad).contentEquals(raw)) return@synchronized false
            file.delete()
            true
        } catch (_: FileNotFoundException) {
            true
        } catch (_: Exception) {
            false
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
            readFile(file).contentEquals(bytes)
        } catch (_: Exception) {
            false
        } finally {
            cleartext.fill(0)
        }
    }

    private fun readFile(source: AtomicFile): ByteArray = source.openRead().use { input ->
        val bytes = ByteArray(MAX_FILE_BYTES + 1)
        var used = 0
        while (used < bytes.size) {
            val count = input.read(bytes, used, bytes.size - used)
            if (count < 0) break
            used += count
        }
        bytes.copyOf(used)
    }

    /** The file or its backup is there although it could not be opened (or the folder is missing): not "no file". */
    private fun traces(): Boolean {
        val base = file.baseFile
        val parent = base.parentFile ?: return true
        return !parent.isDirectory || base.exists() || parent.resolve("$FILE_NAME.bak").exists()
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
        /** #467 review: where an unreadable file is kept aside (one copy). */
        const val BAD_NAME = "v1-direct-chats.bin.bad"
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
