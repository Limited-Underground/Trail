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

/** What reading an [AndroidV1SealedFile] gave. */
internal sealed interface V1SealedLoad {
    /** No file yet. */
    data object Missing : V1SealedLoad
    class Found(val cleartext: ByteArray) : V1SealedLoad
    /** The file is there but can never be read: wrong version or size, failed authentication, its key gone. */
    data object Unreadable : V1SealedLoad
    /** Reading failed this time (a Keystore or storage error); the file itself may well be fine. */
    data object Failed : V1SealedLoad
}

/**
 * One file with private message text (I-236, I-504), saved outside Android backups and encrypted under an app key of
 * its own ([keyAlias]). An unreadable file is kept aside under the same name with ".bad" added.
 */
internal class AndroidV1SealedFile(
    context: Context,
    private val fileName: String,
    private val keyAlias: String,
    maxCleartextBytes: Int,
) {
    private val maxFileBytes = MIN_FILE_BYTES + maxCleartextBytes
    private val badName = "$fileName.bad"
    private val file = AtomicFile(context.noBackupFilesDir.resolve(fileName))

    /**
     * #467 review: each answer on its own, never one null for all. No file: Missing. A file that can never be read
     * (wrong version or size, failed authentication, the key gone or invalidated):
     * Unreadable, and the caller sets it aside before writing. Any other error (Keystore, storage) is Failed: the
     * file may be fine, so the caller writes nothing over it until a later read works.
     */
    fun load(): V1SealedLoad = synchronized(fileLock) {
        val bytes = try {
            readFile(file)
        } catch (_: FileNotFoundException) {
            // AtomicFile.openRead already put a backup back in place; a left-over ".new" is an unfinished first write.
            return@synchronized if (traces()) V1SealedLoad.Failed else V1SealedLoad.Missing
        } catch (_: Exception) {
            return@synchronized V1SealedLoad.Failed
        }
        if (bytes.size !in MIN_FILE_BYTES..maxFileBytes || bytes[0] != FILE_VERSION) {
            return@synchronized V1SealedLoad.Unreadable
        }
        try {
            // No key under the alias: nothing can ever read this file again.
            val key = key(create = false) ?: return@synchronized V1SealedLoad.Unreadable
            val cipher = Cipher.getInstance(TRANSFORMATION)
            cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(TAG_BITS, bytes, 1, IV_BYTES))
            cipher.updateAAD(byteArrayOf(FILE_VERSION))
            V1SealedLoad.Found(cipher.doFinal(bytes, 1 + IV_BYTES, bytes.size - 1 - IV_BYTES))
        } catch (_: AEADBadTagException) {
            V1SealedLoad.Unreadable
        } catch (_: KeyPermanentlyInvalidatedException) {
            V1SealedLoad.Unreadable
        } catch (_: Exception) {
            V1SealedLoad.Failed
        }
    }

    /**
     * #467 review: an unreadable file goes to [badName] (one copy; an older one is replaced) before anything new is
     * written, so history that a later version or a support case might still read is not overwritten. The copy is
     * the file's bytes as they are: ciphertext, never decrypted.
     */
    fun keepAside(): Boolean = synchronized(fileLock) {
        try {
            val raw = readFile(file)
            val bad = AtomicFile(file.baseFile.resolveSibling(badName))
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

    /** Writes [cleartext] encrypted, and clears that array. */
    fun save(cleartext: ByteArray): Boolean = synchronized(fileLock) {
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
        val bytes = ByteArray(maxFileBytes + 1)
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
        return !parent.isDirectory || base.exists() || parent.resolve("$fileName.bak").exists()
    }

    private fun key(create: Boolean): SecretKey? {
        val store = KeyStore.getInstance(KEYSTORE).apply { load(null) }
        if (store.containsAlias(keyAlias)) return store.getKey(keyAlias, null) as? SecretKey
        if (!create) return null
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE).run {
            init(KeyGenParameterSpec.Builder(keyAlias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setKeySize(256)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .build())
            generateKey()
        }
    }

    private companion object {
        const val KEYSTORE = "AndroidKeyStore"
        const val TRANSFORMATION = "AES/GCM/NoPadding"
        const val FILE_VERSION: Byte = 1
        const val IV_BYTES = 12
        const val TAG_BITS = 128
        const val MIN_FILE_BYTES = 1 + IV_BYTES + TAG_BITS / 8
        val fileLock = Any()
    }
}
