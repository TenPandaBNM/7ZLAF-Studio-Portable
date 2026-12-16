package com.github.tenpandabnm.zlafplayer.network

import com.github.tenpandabnm.zlafplayer.BuildConfig
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.URL
import java.net.URLEncoder
import javax.net.ssl.HttpsURLConnection

/** Opt-in, user-initiated HTTPS metadata and cover art lookup (MusicBrainz, CAA, iTunes). */
object MetadataLookup {
    const val USER_AGENT = "7ZLAF-Player/${BuildConfig.VERSION_NAME} ( https://github.com/TenPandaBNM )"
    private const val MIN_INTERVAL_MS = 1100L
    private const val MAX_JSON_BYTES = 2 * 1024 * 1024
    private const val MAX_ARTWORK_BYTES = 8 * 1024 * 1024
    private val UUID_REGEX = Regex("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$")
    private val rateLock = Any()
    private var nextAllowedMonoMs = 0L

    data class Candidate(
        val title: String,
        val artist: String,
        val album: String = "",
        val year: String = "",
        val genre: String = "",
        val coverJpegOrPng: ByteArray? = null,
        val source: String,
    )

    private fun escapeLucenePhrase(s: String): String =
        s.trim().replace("\\", "\\\\").replace("\"", "\\\"")

    suspend fun search(title: String, artist: String): List<Candidate> = withContext(Dispatchers.IO) {
        val cleanTitle = escapeLucenePhrase(title)
        val cleanArtist = escapeLucenePhrase(artist)
        if (cleanTitle.isEmpty() && cleanArtist.isEmpty()) return@withContext emptyList()

        val query = buildString {
            if (cleanTitle.isNotEmpty()) {
                append("recording:\"")
                append(cleanTitle)
                append('"')
            }
            if (cleanArtist.isNotEmpty()) {
                if (isNotEmpty()) append(" AND ")
                append("artist:\"")
                append(cleanArtist)
                append('"')
            }
        }
        val encoded = URLEncoder.encode(query, Charsets.UTF_8.name())
        val mbUrl = "https://musicbrainz.org/ws/2/recording/?query=$encoded&fmt=json&limit=5"
        val body = getHttpsJson(mbUrl, applyMbRateLimit = true)
        val recordings = JSONObject(body).optJSONArray("recordings") ?: JSONArray()
        val out = mutableListOf<Candidate>()
        for (i in 0 until recordings.length()) {
            val rec = recordings.optJSONObject(i) ?: continue
            val recTitle = rec.optString("title", title)
            val recArtist = rec.optJSONArray("artist-credit")?.optJSONObject(0)?.optString("name").orEmpty()
            var album = ""
            var year = ""
            var releaseId: String? = null
            val releases = rec.optJSONArray("releases")
            if (releases != null && releases.length() > 0) {
                val rel = releases.optJSONObject(0) ?: continue
                album = rel.optString("title", "")
                year = rel.optString("date", "").take(4)
                releaseId = rel.optString("id", null)
            }
            var cover: ByteArray? = null
            if (!releaseId.isNullOrBlank() && UUID_REGEX.matches(releaseId)) {
                cover = fetchCoverArt(releaseId)
            }
            if (cover == null) {
                cover = fetchItunesCover(recTitle, recArtist)
            }
            out += Candidate(recTitle, recArtist, album, year, source = "MusicBrainz", coverJpegOrPng = cover)
        }
        if (out.isEmpty()) {
            fetchItunesCover(title, artist)?.let { art ->
                out += Candidate(title, artist, source = "iTunes", coverJpegOrPng = art)
            }
        }
        out
    }

    private suspend fun fetchCoverArt(releaseId: String): ByteArray? =
        try {
            getHttpsBytes("https://coverartarchive.org/release/$releaseId/front-500", applyMbRateLimit = true)
        } catch (_: Exception) {
            null
        }

    private suspend fun fetchItunesCover(title: String, artist: String): ByteArray? =
        try {
            val term = URLEncoder.encode("$title $artist".trim(), Charsets.UTF_8.name())
            val json = JSONObject(getHttpsJson("https://itunes.apple.com/search?term=$term&entity=song&limit=1", applyMbRateLimit = false))
            val results = json.optJSONArray("results") ?: return null
            val artUrl = results.optJSONObject(0)?.optString("artworkUrl100", null)?.replace("100x100", "600x600")
                ?: return null
            if (!artUrl.startsWith("https://", ignoreCase = true)) return null
            getHttpsBytes(artUrl, applyMbRateLimit = false)
        } catch (_: Exception) {
            null
        }

    private suspend fun getHttpsJson(url: String, applyMbRateLimit: Boolean): String {
        val bytes = fetchBounded(url, "application/json", MAX_JSON_BYTES, applyMbRateLimit)
        return String(bytes, Charsets.UTF_8)
    }

    private suspend fun getHttpsBytes(url: String, applyMbRateLimit: Boolean): ByteArray =
        fetchBounded(url, "image/*, */*", MAX_ARTWORK_BYTES, applyMbRateLimit)

    private suspend fun fetchBounded(
        url: String,
        accept: String,
        maxBytes: Int,
        applyMbRateLimit: Boolean,
    ): ByteArray {
        if (applyMbRateLimit) {
            awaitRateLimitSlot()
        }
        if (!url.startsWith("https://", ignoreCase = true)) {
            throw IOException("Refusing non-HTTPS URL")
        }
        val conn = (URL(url).openConnection() as HttpsURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 20_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", USER_AGENT)
            setRequestProperty("Accept", accept)
        }
        try {
            val code = conn.responseCode
            if (code !in 200..299) {
                conn.errorStream?.close()
                throw IOException("HTTP $code for $url")
            }
            if (conn.url?.protocol != "https") {
                throw IOException("Cleartext redirect blocked")
            }
            val declaredLen = conn.contentLengthLong
            if (declaredLen > maxBytes) {
                throw IOException("HTTPS response exceeds ${maxBytes}B safety cap ($declaredLen bytes)")
            }
            return conn.inputStream.use { input ->
                val out = ByteArrayOutputStream(minOf(maxOf(declaredLen.toInt(), 4096), 65536))
                val buf = ByteArray(16384)
                var total = 0
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    total += n
                    if (total > maxBytes) {
                        throw IOException("HTTPS stream exceeded ${maxBytes}B safety cap")
                    }
                    out.write(buf, 0, n)
                }
                out.toByteArray()
            }
        } finally {
            conn.disconnect()
        }
    }

    private suspend fun awaitRateLimitSlot() {
        val waitMs: Long
        synchronized(rateLock) {
            val now = System.nanoTime() / 1_000_000L
            val slot = maxOf(now, nextAllowedMonoMs)
            nextAllowedMonoMs = slot + MIN_INTERVAL_MS
            waitMs = slot - now
        }
        if (waitMs > 0L) {
            delay(waitMs)
        }
    }
}
