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

/**
 * Opt-in, user-initiated HTTPS metadata and cover art lookup backed by MusicBrainz, Cover Art
 * Archive (CAA), and the iTunes Search API.
 *
 * Enforces HTTPS-only connections (blocking cleartext redirects), MusicBrainz's ~1 req/s rate limit,
 * and bounded in-memory payload caps for both JSON responses and downloaded artwork.
 */
object MetadataLookup {
    /** HTTP `User-Agent` header identifying this app build on MusicBrainz, CAA, and iTunes requests. */
    const val USER_AGENT = "7ZLAF-Player/${BuildConfig.VERSION_NAME} ( https://github.com/TenPandaBNM )"
    private const val MIN_INTERVAL_MS = 1100L
    private const val MAX_JSON_BYTES = 2 * 1024 * 1024
    private const val MAX_ARTWORK_BYTES = 8 * 1024 * 1024
    private val UUID_REGEX = Regex("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$")
    private val rateLock = Any()
    private var nextAllowedMonoMs = 0L

    /**
     * A single metadata/artwork match returned by [search].
     *
     * @property title Recording title reported by the provider (or the query fallback).
     * @property artist Primary credited artist name, or empty if unavailable.
     * @property album Release/album title, or empty if unavailable.
     * @property year Four-digit release year prefix, or empty if unavailable.
     * @property genre Genre string when supplied by a provider, or empty.
     * @property coverJpegOrPng Raw JPEG/PNG artwork bytes bounded by 8 MiB, or `null` if no cover was found.
     * @property source Provider name that produced this candidate (e.g., `"MusicBrainz"`, `"iTunes"`).
     */
    data class Candidate(
        val title: String,
        val artist: String,
        val album: String = "",
        val year: String = "",
        val genre: String = "",
        val coverJpegOrPng: ByteArray? = null,
        val source: String,
    )

    /** Escapes backslashes and double quotes for safe embedding in a MusicBrainz Lucene phrase query. */
    private fun escapeLucenePhrase(s: String): String =
        s.trim().replace("\\", "\\\\").replace("\"", "\\\"")

    /**
     * Searches MusicBrainz for up to 5 recording candidates matching [title] and [artist], enriching
     * each with cover art from Cover Art Archive or an iTunes fallback.
     *
     * If MusicBrainz yields no candidates, attempts a direct iTunes artwork fallback. Executes on
     * [Dispatchers.IO].
     *
     * @param title Track title query (may be blank if [artist] is provided).
     * @param artist Artist name query (may be blank if [title] is provided).
     * @return List of matching [Candidate]s, or an empty list if both inputs are blank or no matches exist.
     * @throws IOException if the primary MusicBrainz HTTPS request fails or violates response bounds.
     */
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

    /**
     * Fetches the 500px front cover from Cover Art Archive for a validated MusicBrainz release UUID.
     *
     * @return Image bytes, or `null` on network/HTTP failure.
     */
    private suspend fun fetchCoverArt(releaseId: String): ByteArray? =
        try {
            getHttpsBytes("https://coverartarchive.org/release/$releaseId/front-500", applyMbRateLimit = true)
        } catch (_: Exception) {
            null
        }

    /**
     * Queries the iTunes Search API for a song match and downloads its 600x600 HTTPS artwork.
     *
     * @return Image bytes, or `null` if no HTTPS artwork URL is found or the request fails.
     */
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

    /**
     * Executes an HTTPS `GET` request with timeouts, cleartext-redirect rejection, optional
     * MusicBrainz rate limiting, and a hard [maxBytes] payload cap.
     *
     * @param url Target HTTPS URL.
     * @param accept HTTP `Accept` header value.
     * @param maxBytes Maximum permitted response size in bytes.
     * @param applyMbRateLimit When `true`, suspends until the next MusicBrainz rate-limit slot.
     * @return Full response body bytes.
     * @throws IOException on non-HTTPS URLs/redirects, non-2xx HTTP status, I/O errors, or payloads exceeding [maxBytes].
     */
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

    /**
     * Atomically reserves the next MusicBrainz/CAA request time slot (spaced at least
     * `MIN_INTERVAL_MS` apart on the monotonic clock) and suspends until that slot arrives.
     */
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
