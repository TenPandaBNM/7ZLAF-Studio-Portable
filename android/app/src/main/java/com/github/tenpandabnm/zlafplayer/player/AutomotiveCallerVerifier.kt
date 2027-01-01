package com.github.tenpandabnm.zlafplayer.player

import android.content.Context
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.os.Build
import android.os.Process
import androidx.media3.session.MediaSession
import java.security.MessageDigest

/**
 * Verifies callers connecting to [ZlafMediaSessionService] via Media3 / Android Auto /
 * `MediaBrowserService`. Allows in-process callers, system UI, trusted Media3 controllers,
 * debuggable callers when this build itself is debuggable, and Google projection / assistant
 * packages verified by SHA-256 signing certificate digests.
 */
object AutomotiveCallerVerifier {
    /** Sentinel package name reported by Android's legacy `MediaBrowserService` bootstrap path. */
    const val LEGACY_BOOTSTRAP_PACKAGE = "android.media.session.MediaController"

    /** Android Auto (Gearhead) companion package name. */
    const val PKG_ANDROID_AUTO = "com.google.android.projection.gearhead"

    /** Google Play Services package name. */
    const val PKG_GMS = "com.google.android.gms"

    /** Google App (search / voice assistant) package name. */
    const val PKG_GOOGLE_APP = "com.google.android.googlequicksearchbox"

    /** Android Automotive / Car Assistant package name. */
    const val PKG_CAR_ASSISTANT = "com.google.android.carassistant"

    // Official Google release signing certificate SHA-256 digests (uppercase hex, no separators).
    private const val DIGEST_ANDROID_AUTO_RELEASE =
        "FDB00C43DBDE8B51CB312AA81D3B5FA17713ADB94B28F598D77F8EB89DACEEDF"
    private const val DIGEST_GOOGLE_PLATFORM_RELEASE =
        "F0FD6C5B410F25CB25C3B53346C8972FAE30F8EE7411DF910480AD6B2D60DB83"
    private const val DIGEST_GOOGLE_ROTATED_RELEASE =
        "1CA8DCC0BED3CBD872D2CB791200C0292CA9975768A82D676B8B424FB65B5295"

    /** Allowlist mapping trusted Google automotive package names to their accepted SHA-256 signing certificate digests. */
    internal val ALLOWED_PACKAGE_DIGESTS: Map<String, Set<String>> = mapOf(
        PKG_ANDROID_AUTO to setOf(
            DIGEST_ANDROID_AUTO_RELEASE,
            DIGEST_GOOGLE_PLATFORM_RELEASE,
            DIGEST_GOOGLE_ROTATED_RELEASE,
        ),
        PKG_GMS to setOf(
            DIGEST_GOOGLE_PLATFORM_RELEASE,
            DIGEST_GOOGLE_ROTATED_RELEASE,
            DIGEST_ANDROID_AUTO_RELEASE,
        ),
        PKG_GOOGLE_APP to setOf(
            DIGEST_GOOGLE_PLATFORM_RELEASE,
            DIGEST_GOOGLE_ROTATED_RELEASE,
        ),
        PKG_CAR_ASSISTANT to setOf(
            DIGEST_GOOGLE_PLATFORM_RELEASE,
            DIGEST_GOOGLE_ROTATED_RELEASE,
            DIGEST_ANDROID_AUTO_RELEASE,
        ),
    )

    /**
     * Returns `true` when [controllerInfo] represents Android's unauthenticated legacy
     * `MediaController` bootstrap sentinel (`uid < 0` and [LEGACY_BOOTSTRAP_PACKAGE]).
     *
     * @param controllerInfo Incoming Media3 controller metadata.
     * @return `true` if this is the legacy bootstrap sentinel rather than a real UID-backed caller.
     */
    fun isLegacyBootstrapSentinel(controllerInfo: MediaSession.ControllerInfo): Boolean =
        controllerInfo.uid < 0 && controllerInfo.packageName == LEGACY_BOOTSTRAP_PACKAGE

    /**
     * Determines whether an incoming Media3 controller is authorized to bind and browse.
     *
     * Grants access to:
     * 1. Same-UID callers, [Process.SYSTEM_UID], and Media3-trusted controllers (`isTrusted`).
     * 2. Debuggable caller packages whose UID owns [MediaSession.ControllerInfo.packageName],
     *    only when this app build is itself debuggable.
     * 3. Allowlisted Google automotive packages whose UID matches and whose signing certificate
     *    SHA-256 digest appears in [ALLOWED_PACKAGE_DIGESTS].
     *
     * @param context Context used to query [PackageManager] and this app's debuggable flag.
     * @param controllerInfo Incoming controller identity to verify.
     * @return `true` if the controller is permitted to connect, `false` otherwise.
     */
    fun isAllowedController(
        context: Context,
        controllerInfo: MediaSession.ControllerInfo,
    ): Boolean {
        val uid = controllerInfo.uid
        if (uid == Process.myUid() || uid == Process.SYSTEM_UID || controllerInfo.isTrusted) {
            return true
        }
        val packageName = controllerInfo.packageName
        if (packageName.isBlank()) return false

        val pm = context.packageManager
        val packagesForUid = runCatching { pm.getPackagesForUid(uid) }.getOrNull() ?: return false
        if (packageName !in packagesForUid) return false

        val selfDebuggable = (context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0
        if (selfDebuggable && isPackageDebuggable(pm, packageName)) {
            return true
        }

        val expectedDigests = ALLOWED_PACKAGE_DIGESTS[packageName] ?: return false
        val actualDigests = getSigningCertSha256Digests(pm, packageName)
        return isAllowedDigest(packageName, actualDigests)
    }

    /**
     * Checks whether any digest in [actualDigests] matches the allowlisted SHA-256 signing
     * certificate digests for [packageName] (case-insensitive).
     *
     * @param packageName Caller package name.
     * @param actualDigests Hex-encoded SHA-256 digests extracted from the caller's APK signatures.
     * @return `true` if [packageName] is allowlisted and at least one digest matches.
     */
    internal fun isAllowedDigest(packageName: String, actualDigests: Set<String>): Boolean {
        val expected = ALLOWED_PACKAGE_DIGESTS[packageName] ?: return false
        if (actualDigests.isEmpty()) return false
        return actualDigests.any { it.uppercase() in expected }
    }

    /**
     * Computes the uppercase, separator-free SHA-256 hex digest of [bytes].
     *
     * @param bytes Raw input bytes (typically an X.509 signing certificate encoding).
     * @return 64-character uppercase hexadecimal SHA-256 string.
     */
    internal fun sha256Hex(bytes: ByteArray): String {
        val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
        val hex = CharArray(digest.size * 2)
        val digits = HEX_UPPER
        for (i in digest.indices) {
            val v = digest[i].toInt() and 0xFF
            hex[i * 2] = digits[v ushr 4]
            hex[i * 2 + 1] = digits[v and 0x0F]
        }
        return String(hex)
    }

    private fun isPackageDebuggable(pm: PackageManager, packageName: String): Boolean =
        try {
            val appInfo = pm.getApplicationInfo(packageName, 0)
            (appInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE) != 0
        } catch (_: Exception) {
            false
        }

    /**
     * Extracts uppercase SHA-256 digests for [packageName]'s signing certificates, using
     * `GET_SIGNING_CERTIFICATES` (including certificate rotation history on single-signer APKs) on
     * API 28+ and falling back to legacy `GET_SIGNATURES` on API 26–27.
     */
    @Suppress("DEPRECATION")
    private fun getSigningCertSha256Digests(pm: PackageManager, packageName: String): Set<String> =
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                val info = pm.getPackageInfo(packageName, PackageManager.GET_SIGNING_CERTIFICATES)
                val signingInfo = info.signingInfo ?: return emptySet()
                val certs = if (signingInfo.hasMultipleSigners()) {
                    signingInfo.apkContentsSigners
                } else {
                    signingInfo.signingCertificateHistory
                } ?: return emptySet()
                certs.mapTo(LinkedHashSet()) { sha256Hex(it.toByteArray()) }
            } else {
                val info = pm.getPackageInfo(packageName, PackageManager.GET_SIGNATURES)
                val sigs = info.signatures ?: return emptySet()
                sigs.mapTo(LinkedHashSet()) { sha256Hex(it.toByteArray()) }
            }
        } catch (_: Exception) {
            emptySet()
        }

    private val HEX_UPPER = "0123456789ABCDEF".toCharArray()
}
