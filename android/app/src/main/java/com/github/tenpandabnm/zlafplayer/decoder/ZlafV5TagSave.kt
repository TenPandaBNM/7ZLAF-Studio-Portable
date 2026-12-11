package com.github.tenpandabnm.zlafplayer.decoder

import android.content.ContentResolver
import android.content.Context
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

object ZlafV5TagSave {
    suspend fun writeNewDocument(
        context: Context,
        targetUri: Uri,
        sourceBytes: ByteArray,
        fields: Map<String, String>,
        artwork: SevenZlafV5TagWriter.ArtworkChange,
    ) = withContext(Dispatchers.IO) {
        val updated = SevenZlafV5TagWriter.update(sourceBytes, fields, artwork)
        writeAtomically(context, context.contentResolver, targetUri, updated)
    }

    private fun writeAtomically(context: Context, resolver: ContentResolver, uri: Uri, bytes: ByteArray) {
        val temp = File.createTempFile("zlaf-tag-", ".7zlaf", context.cacheDir)
        try {
            temp.writeBytes(bytes)
            resolver.openOutputStream(uri, "wt")?.use { out ->
                temp.inputStream().use { it.copyTo(out) }
            } ?: throw IOException("Cannot open output stream")
            temp.delete()
        } catch (error: Exception) {
            temp.delete()
            throw error
        }
    }
}