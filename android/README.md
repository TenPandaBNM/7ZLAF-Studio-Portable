# Android player

Open this directory in Android Studio with JDK 17. The project uses the Android
Gradle Plugin, Gradle wrapper, Kotlin Compose plugin, and SDK levels specified
in `gradle/libs.versions.toml`.

```bash
./gradlew :app:copyNamedDebugApk
```

The command writes a debug-signed APK to `dist/7ZLAF-Player-V0.0.0.4-a.apk`
with version `0.0.0.4-a`.

## Playback

Loop modes (Off / All / One), Fisher-Yates shuffle, volume and mute, and
lock-screen MediaSession controls stay in sync with in-app transport. The queue
list remains canonical while shuffle only permutes play order.

The player alternates the subtitle badge between album/year/genre, V6 encoder
provenance (when present), and decoded sample rate / bit depth.

## DSP

A 10-band RBJ peaking EQ (Studio band layout) runs in `AudioEngine` with a
zero-cost bypass when disabled or flat. `PlayerScreen` shows a 15-band
log-frequency spectrum driven by post-EQ mono samples (toggle in Settings).

## Tags

`.7ZLAF` v5 metadata and `7ZART` artwork can be edited and saved as a **new**
SAF document (`Save tagged copy`); the LZMA audio stream is never re-encoded.
Online lookup (opt-in) queries MusicBrainz, Cover Art Archive, and iTunes over
HTTPS only, with `User-Agent: 7ZLAF-Player/0.0.0.4-a` and ≥ 1100 ms spacing.

## Appearance

On Android 16 and newer, Material 3 Expressive follows the system light/dark
setting and uses wallpaper-based colors. It can be turned off in Settings or
About to restore the original dark interface; older Android versions use that
interface.

The Android app package is `com.github.tenpandabnm.zlafplayer`. It opens
`.7ZLAF`, WAV, FLAC, MP3, M4A, AAC, Ogg, Opus, AIFF and CAF files and folder
document trees through the Storage Access Framework. `.7ZLAF` decoding uses the
first-party decoder with `org.tukaani:xz` (0BSD); uncompressed WAV/AIFF/CAF use
`UncompressedAudioReader`; compressed standard formats use Android platform
`MediaExtractor` and `MediaCodec` (zero FFmpeg / copyleft runtime dependencies).

Playback uses an `AudioTrack` stream with mono and stereo PCM. Cover art
precedence is embedded `7ZART` in the track, then the validated `art_file`
sidecar (for example `cover.7zart`) in the same folder, then folder heuristics
(`cover.7zart`, `cover.jpg`, stem-matched images, and similar names discovered
during a folder-tree scan).

**SAF scope:** Opening a **folder** (`Open document tree`) retains tree access
so the player can list sibling files and decode external `.7zart` sidecars.
Opening **individual files** (`Open document`) keeps read access only to those
files; without a persisted tree URI the app cannot read sibling `art_file`
sidecars and will show the default placeholder unless artwork is embedded in
the track. Missing folder permission never crashes playback—the resolver
fails closed with a warning log and no cover image.