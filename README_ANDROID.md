# Android player

Open this directory in Android Studio with JDK 17. The project uses the Android
Gradle Plugin, Gradle wrapper, Kotlin Compose plugin, and SDK levels specified
in `gradle/libs.versions.toml`.

```bash
./gradlew :app:copyNamedDebugApk
```

The command writes a debug-signed APK to `dist/7ZLAF Player.apk` with version
`0.0.0.1-a`.

The Android app package is `com.github.tenpandabnm.zlafplayer`.
It opens `.7ZLAF` files and folder document trees through the Storage Access
Framework. Playback is supplied by an `AudioTrack` stream; decoder output is
tested separately from playback conversion.
