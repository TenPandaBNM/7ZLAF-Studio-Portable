# Android player

Open this directory in Android Studio with JDK 17. The project uses the Android
Gradle Plugin, Gradle wrapper, Kotlin Compose plugin, and SDK levels specified
in `../dependencies/android/libs.versions.toml`.

```bash
./gradlew :app:copyNamedDebugApk
```

The command writes a debug-signed APK to `dist/7ZLAF-Player-V0.0.0.2-a.apk`
with version `0.0.0.2-a`. The player alternates the artist badge with the
decoded track's sample rate and bit depth.

On Android 16 and newer, Material 3 Expressive follows the system light/dark
setting and uses wallpaper-based colors. It can be turned off in About to
restore the original dark interface; older Android versions use that interface.
The Expressive player logo uses the supplied vector artwork and follows the
active Material color scheme. On Android 16 and newer, the launcher icon
supports system-themed icons when the launcher and its settings enable them;
this is controlled separately from the in-app switch.

The Android app package is `com.github.tenpandabnm.zlafplayer`.
It opens `.7ZLAF`, WAV, FLAC, MP3, M4A, AAC, Ogg, Opus, AIFF, WavPack,
Monkey's Audio, WMA and CAF files and folder document trees through the Storage
Access Framework. Standard audio decoding uses
[FFmpegKit](https://github.com/ffmpegkit-maintained/ffmpeg) (LGPL 3.0),
whose published native libraries support arm64-v8a and x86_64. On 32-bit
devices, standard audio decoding is unavailable; `.7ZLAF` remains supported.
Playback supports mono and stereo and is supplied by an `AudioTrack` stream.
When a folder is selected, embedded artwork takes precedence; otherwise a
matching image or folder cover in the same directory is used.
