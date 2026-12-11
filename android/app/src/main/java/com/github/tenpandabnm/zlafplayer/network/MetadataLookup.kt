package com.github.tenpandabnm.zlafplayer.network

import com.github.tenpandabnm.zlafplayer.BuildConfig
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.net.URL
import java.net.URLEncoder
import javax.net.ssl.HttpsURLConnection

/** Opt-in, user-initiated HTTPS metadata and cover art lookup (MusicBrainz, CAA, iTunes). */
object MetadataLookup {
    const val USER_AGENT = "7ZLAF-Player/${BuildConfig.VERSION_NAME} ( https://github.com/TenPandaBNM )"
    private const val MIN_INTERVAL_MS = 1100L
    @Volatile private var lastRequestAt = 0L

    data class Candidate(
        val title: String,
        val artist: String,
        val album: String = "",
        val year: String = "",
        val genre: String = "",
        val coverJpegOrPng: ByteArray? = null,
        val source: String,
    )

    suspend fun search(title: String, artist: String): List<Candidate> {
        val query = buildString {
            append("recording:")
            append('"')
            append(title.trim())
            append('"')
            if (artist.isNotBlank()) {
                append(" AND artist:")
                append('"')
                append(artist.trim())
                append('"')
            }
        }
        val encoded = URLEncoder.encode(query, Charsets.UTF_8.name())
        val mbUrl =
            "https://musicbrainz.org/ws/2/recording/?query=$encoded&fmt=json&limit=5"
        val body = getHttps(mbUrl)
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
            if (!releaseId.isNullOrBlank()) {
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
        return out
    }

    private fun fetchCoverArt(releaseId: String): ByteArray? =
        try {
            getHttpsBytes("https://coverartarchive.org/release/$releaseId/front-500")
        } catch (_: Exception) {
            null
        }

    private fun fetchItunesCover(title: String, artist: String): ByteArray? =
        try {
            val term = URLEncoder.encode("$title $artist", Charsets.UTF_8.name())
            val json = JSONObject(getHttps("https://itunes.apple.com/search?term=$term&entity=song&limit=1"))
            val results = json.optJSONArray("results") ?: return null
            val artUrl = results.optJSONObject(0)?.optString("artworkUrl100", null)?.replace("100x100", "600x600")
                ?: return null
            getHttpsBytes(artUrl)
        } catch (_: Exception) {
            null
        }

  private fun getHttps(url: String): String {
        val conn = open(url)
        return conn.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
    }

    private fun getHttpsBytes(url: String): ByteArray {
        val conn = open(url)
        return conn.inputStream.use { it.readBytes() }
    }

    private fun open(url: String): HttpsURLConnection {
        rateLimit()
        val conn = (URL(url).openConnection() as HttpsURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 20_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", USER_AGENT)
            setRequestProperty("Accept", "application/json")
        }
        val code = conn.responseCode
        if (code !in 200..299) {
            conn.errorStream?.close()
            conn.disconnect()
            throw IOException("HTTP $code for $url")
        }
        if (conn.url?.protocol != "https") {
            conn.disconnect()
            throw IOException("Cleartext redirect blocked")
        }
        return conn
    }

    @Synchronized
    private fun rateLimit() {
        val now = System.currentTimeMillis()
        val wait = MIN_INTERVAL_MS - (now - lastRequestAt)
        if (wait > 0) Thread.sleep(wait)
        lastRequestAt = System.currentTimeMillis()
    }
}