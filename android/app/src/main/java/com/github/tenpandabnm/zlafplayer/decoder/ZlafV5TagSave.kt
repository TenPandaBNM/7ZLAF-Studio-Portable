package com.github.tenpandabnm.zlafplayer.decoder

import android.content.ContentResolver
import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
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
        val ctx = currentCoroutineContext()
        val resolver = context.contentResolver
        val temp = File.createTempFile("zlaf-tag-", ".7zlaf", context.cacheDir)
        var targetWritten = false
        try {
            BufferedOutputStream(temp.outputStream(), 65536).use { tempOut ->
                SevenZlafV5TagWriter.updateStream(
                    input = sourceBytes.inputStream(),
                    sourceLength = sourceBytes.size.toLong(),
                    output = tempOut,
                    tagUpdates = fields,
                    artwork = artwork,
                    checkCancelled = { ctx.ensureActive() },
                )
                tempOut.flush()
            }
            val outStream = resolver.openOutputStream(targetUri, "wt")
                ?: throw IOException("Cannot open output document")
            outStream.use { out ->
                temp.inputStream().use { it.copyTo(out) }
                out.flush()
            }
            targetWritten = true
        } catch (t: Throwable) {
            if (!targetWritten) {
                runCatching { DocumentsContract.deleteDocument(resolver, targetUri) }
            }
            throw t
        } finally {
            temp.delete()
        }
    }

    suspend fun writeNewDocument(
        context: Context,
        targetUri: Uri,
        sourceUri: Uri,
        fields: Map<String, String>,
        artwork: SevenZlafV5TagWriter.ArtworkChange,
    ) = withContext(Dispatchers.IO) {
        val ctx = currentCoroutineContext()
        val resolver = context.contentResolver
        val temp = File.createTempFile("zlaf-tag-", ".7zlaf", context.cacheDir)
        var targetWritten = false
        try {
            val sourceInput = resolver.openInputStream(sourceUri)
                ?: throw IOException("Cannot open source .7ZLAF document")
            BufferedInputStream(sourceInput, 65536).use { inStream ->
                BufferedOutputStream(temp.outputStream(), 65536).use { tempOut ->
                    SevenZlafV5TagWriter.updateStream(
                        input = inStream,
                        sourceLength = -1L,
                        output = tempOut,
                        tagUpdates = fields,
                        artwork = artwork,
                        checkCancelled = { ctx.ensureActive() },
                    )
                    tempOut.flush()
                }
            }
            val outStream = resolver.openOutputStream(targetUri, "wt")
                ?: throw IOException("Cannot open output document")
            outStream.use { out ->
                BufferedInputStream(temp.inputStream(), 65536).use { stagedIn ->
                    val buf = ByteArray(65536)
                    while (true) {
                        ctx.ensureActive()
                        val n = stagedIn.read(buf)
                        if (n < 0) break
                        out.write(buf, 0, n)
                    }
                    out.flush()
                }
            }
            targetWritten = true
        } catch (t: Throwable) {
            if (!targetWritten) {
                runCatching { DocumentsContract.deleteDocument(resolver, targetUri) }
            }
            throw t
        } finally {
            temp.delete()
        }
    }
}
