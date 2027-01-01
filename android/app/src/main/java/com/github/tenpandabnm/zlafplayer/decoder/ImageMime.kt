package com.github.tenpandabnm.zlafplayer.decoder

/**
 * Magic-byte image MIME type detector used for artwork inspection and tag-writer validation.
 */
object ImageMime {
    /**
     * Sniffs the MIME type of [data] from its leading magic bytes.
     *
     * Recognizes PNG, JPEG, WebP (`RIFF....WEBP`), GIF (`GIF87a`/`GIF89a`), and BMP (`BM`);
     * returns `"application/octet-stream"` for shorter or unrecognized payloads.
     */
    fun detect(data: ByteArray): String {
        if (data.size < 4) return "application/octet-stream"
        if (data.size >= 8 && data.copyOfRange(0, 8).contentEquals(
                byteArrayOf(
                    0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
                ),
            )
        ) {
            return "image/png"
        }
        if (data.size >= 3 && data[0] == 0xFF.toByte() && data[1] == 0xD8.toByte() && data[2] == 0xFF.toByte()) {
            return "image/jpeg"
        }
        if (data.size >= 12 && String(data, 0, 4, Charsets.US_ASCII) == "RIFF" &&
            String(data, 8, 4, Charsets.US_ASCII) == "WEBP"
        ) {
            return "image/webp"
        }
        if (data.size >= 6 && (String(data, 0, 6, Charsets.US_ASCII) == "GIF87a" || String(data, 0, 6, Charsets.US_ASCII) == "GIF89a")) {
            return "image/gif"
        }
        if (data.size >= 2 && data[0] == 'B'.code.toByte() && data[1] == 'M'.code.toByte()) return "image/bmp"
        return "application/octet-stream"
    }

    /**
     * Returns `true` if [data] is a PNG or JPEG image accepted as embedded `.7ZLAF` cover art.
     */
    fun isSupportedCover(data: ByteArray): Boolean {
        val mime = detect(data)
        return mime == "image/png" || mime == "image/jpeg"
    }
}