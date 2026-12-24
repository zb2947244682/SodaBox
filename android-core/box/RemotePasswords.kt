package com.jdjy.litebox

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

internal class RemotePasswords(context: Context) {
    private val prefs = context.getSharedPreferences("remotePasswords", Context.MODE_PRIVATE)
    private val alias = "soda.remote.passwords"

    private fun key(): SecretKey {
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        return store.getKey(alias, null) as? SecretKey ?: KeyGenerator.getInstance("AES", "AndroidKeyStore").run {
            init(KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes("GCM").setEncryptionPaddings("NoPadding").build())
            generateKey()
        }
    }

    fun read(id: String): String? = runCatching {
        val data = Base64.decode(prefs.getString(id, null) ?: return null, Base64.NO_WRAP)
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, data, 0, 12))
        cipher.updateAAD(id.toByteArray())
        cipher.doFinal(data, 12, data.size - 12).decodeToString()
    }.getOrNull()

    fun save(id: String, password: String): Boolean = runCatching {
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key())
        cipher.updateAAD(id.toByteArray())
        val data = cipher.iv + cipher.doFinal(password.toByteArray())
        prefs.edit().putString(id, Base64.encodeToString(data, Base64.NO_WRAP)).commit()
    }.getOrDefault(false)

    fun forget(id: String) = prefs.edit().remove(id).apply()
}
