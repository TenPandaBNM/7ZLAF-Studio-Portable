# Symphonia Isolated Crate Dependency & Licence Audit Report

- **Crate:** `android/rust/zlaf_symphonia_jni` (`libzlaf_symphonia_jni.so`)
- **Crate licence:** `MPL-2.0` (isolated file-level boundary; full verbatim text in `android/rust/zlaf_symphonia_jni/LICENSE-MPL-2.0`)
- **Host Kotlin bridge:** `android/app/src/main/java/com/github/tenpandabnm/zlafplayer/decoder/SymphoniaJniBridge.kt` (`MIT` — zero MPL-2.0 code copied)
- **Pinned Symphonia version:** `symphonia = "=0.5.5"`
- **Upstream Git repository / tag / commit:** `https://github.com/pdeljanov/Symphonia`, tag `v0.5.5`, commit `6d533f26150953a882a6a111ebd13f0abf7129d5`
- **Features enabled:** `default-features = false`, pure-Rust only: `["flac", "mp3", "aac", "isomp4", "ogg", "vorbis", "pcm", "wav", "alac", "aiff"]`
- **Total packages in `Cargo.lock`:** `56` (1 local crate + 13 Symphonia MPL-2.0 crates + 42 permissive crates)
- **Hard gate — GPL / LGPL / AGPL check:** **PASS — 0 `GPL`, 0 `LGPL`, and 0 `AGPL` crates anywhere in `Cargo.lock`.**

## Compliance & Isolation Summary

1. **File-level MPL-2.0 isolation:** All MPL-2.0 source lives strictly under `android/rust/zlaf_symphonia_jni/` with `// SPDX-License-Identifier: MPL-2.0` headers and the verbatim `LICENSE-MPL-2.0` text. No MPL-2.0 source code is copied into MIT-licensed Kotlin, Java, C, or C++ files.
2. **Dynamic boundary on Android:** `libzlaf_symphonia_jni.so` is compiled as a standalone shared library (`cdylib`) loaded via `System.loadLibrary("zlaf_symphonia_jni")` and accessed strictly across the JNI ABI. Under MPL-2.0 §3.3 ("Larger Work"), combining the MPL-2.0 `.so` with the MIT Android app does not relicense the MIT app files.
3. **Distribution obligations:**
   - Include the verbatim `MPL-2.0` licence text and a pointer to the `zlaf_symphonia_jni` crate source (and upstream `pdeljanov/Symphonia` `v0.5.5` commit `6d533f26150953a882a6a111ebd13f0abf7129d5`) in app open-source notices / release documentation.
   - Preserve copyright and licence notices for all permissive transitive crates (`MIT`, `Apache-2.0`, `BSD-3-Clause`, `Zlib`, `Unlicense`, `Unicode-3.0`) included in the APK.
   - Any modifications made directly to MPL-2.0-covered files (`android/rust/zlaf_symphonia_jni/**` or patched `symphonia-*` crates) must remain available under `MPL-2.0`.
4. **No patent / DRM / GPL codec dependencies:** Only pure-Rust Symphonia containers and codecs are enabled; no FFmpeg, libmad, libfaad, libflac C bindings, or GPL/LGPL libraries are linked.
5. **Android 8.0 AOSP (`API 26`) runtime safety:** Built with NDK `27.3.13750724` API-26 Clang wrappers (`-D__ANDROID_API__=26`, `-Wl,-z,max-page-size=16384`), verified for zero `SHT_RELR` / `DT_RELR`, `DT_NEEDED` = `["libc.so", "libdl.so", "libm.so"]`, and zero strong post-API-26 Bionic undefined symbols (`getrandom` is emitted by Rust `std` solely as an unversioned `STB_WEAK` optional probe with fallback, which resolves to `NULL` cleanly on API 26 without failing `dlopen`). Uses `libc::pread64` (`off64_t`) for >2 GiB file support on 32-bit ARMv7 and x86.

## 4-ABI Android API-26 ELF Verification

| ABI | Rust Triple | Stripped Size | `RELR` | `DT_NEEDED` | Strong Undef (API-26 sysroot) | Weak Optional | JNI Exports |
| :--- | :--- | ---: | :--- | :--- | :--- | :--- | :--- |
| `arm64-v8a` | `aarch64-linux-android` | `1,909,480` B | `0` | `libc.so`, `libdl.so`, `libm.so` | `57` (all present) | `getrandom` | `6/6` |
| `armeabi-v7a` | `armv7-linux-androideabi` | `1,612,956` B | `0` | `libc.so`, `libdl.so`, `libm.so` | `50` (all present) | `getrandom` | `6/6` |
| `x86_64` | `x86_64-linux-android` | `2,064,744` B | `0` | `libc.so`, `libdl.so`, `libm.so` | `56` (all present) | `getrandom` | `6/6` |
| `x86` | `i686-linux-android` | `2,235,172` B | `0` | `libc.so`, `libdl.so`, `libm.so` | `56` (all present) | `getrandom` | `6/6` |

## Complete `Cargo.lock` Inventory (56 Crates)

| Crate | Version | Licence | Upstream Repository | Copyright / Authors | `Cargo.lock` Checksum (prefix) | Obligations |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `arrayvec` | `0.7.9` | `MIT OR Apache-2.0` | https://github.com/bluss/arrayvec | Copyright (c) Ulrik Sverdrup "bluss" 2015-2023 | `47a64a0fd06e` | Retain MIT/Apache-2.0 notice |
| `bitflags` | `1.3.2` | `MIT/Apache-2.0` | https://github.com/bitflags/bitflags | Copyright (c) 2014 The Rust Project Developers | `bef38d45163c` | Retain MIT/Apache-2.0 notice |
| `bytemuck` | `1.25.2` | `Zlib OR Apache-2.0 OR MIT` | https://github.com/Lokathor/bytemuck | Copyright (c) 2019 Daniel "Lokathor" Gee | `95832e849adf` | Retain Zlib/Apache-2.0/MIT notice |
| `bytes` | `1.12.2` | `MIT` | https://github.com/tokio-rs/bytes | Copyright (c) 2018 Carl Lerche | `776dfebd015e` | Retain MIT notice |
| `cesu8` | `1.1.0` | `Apache-2.0/MIT` | https://github.com/emk/cesu8-rs | Eric Kidd <git@randomhacks.net> | `6d43a04d8753` | Retain Apache-2.0/MIT notice |
| `cfg-if` | `1.0.5` | `MIT OR Apache-2.0` | https://github.com/rust-lang/cfg-if | Copyright (c) 2014 Alex Crichton | `4e7648175b45` | Retain MIT/Apache-2.0 notice |
| `combine` | `4.6.10` | `MIT` | https://github.com/Marwes/combine | Copyright (c) 2015 Markus Westerlind | `4975c25ba6a0` | Retain MIT notice |
| `core_detect` | `1.0.0` | `MIT/Apache-2.0` | https://github.com/thomcc/core_detect | Copyright (c) 2017-2020 The Rust Project Developers | `7f8f80099a98` | Retain MIT/Apache-2.0 notice |
| `encoding_rs` | `0.8.44` | `(Apache-2.0 OR MIT) AND BSD-3-Clause` | https://github.com/hsivonen/encoding_rs | Copyright Mozilla Foundation | `89253175e704` | Retain Apache-2.0/MIT and BSD-3-Clause notice |
| `extended` | `0.1.0` | `MIT` | https://github.com/depp/extended-rs | Copyright 2022 Dietrich Epp | `af9673d8203f` | Retain MIT notice |
| `jni` | `0.21.1` | `MIT/Apache-2.0` | https://github.com/jni-rs/jni-rs | Copyright (c) 2016 Prevoty, Inc. and jni-rs contributors | `1a87aa2bb7d2` | Retain MIT/Apache-2.0 notice |
| `jni-sys` | `0.3.1` | `MIT OR Apache-2.0` | https://github.com/jni-rs/jni-sys | Copyright (c) 2015 The rust-jni-sys Developers | `41a652e1f9b6` | Retain MIT/Apache-2.0 notice |
| `jni-sys` | `0.4.1` | `MIT OR Apache-2.0` | https://github.com/jni-rs/jni-sys | Copyright (c) 2015 The rust-jni-sys Developers | `c6377a88cb39` | Retain MIT/Apache-2.0 notice |
| `jni-sys-macros` | `0.4.1` | `MIT OR Apache-2.0` | https://github.com/jni-rs/jni-sys | Robert Bragg <robert@sixbynine.org> | `38c0b942f458` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `lazy_static` | `1.5.1` | `MIT OR Apache-2.0` | https://github.com/rust-lang-nursery/lazy-static.rs | Marvin Löbel <loebel.marvin@gmail.com> | `20870f649af7` | Retain MIT/Apache-2.0 notice |
| `libc` | `0.2.192` | `MIT OR Apache-2.0` | https://github.com/rust-lang/libc | Copyright (c) The Rust Project Developers | `8cccbe505377` | Unix/Android target only; retain MIT/Apache-2.0 notice |
| `log` | `0.4.35` | `MIT OR Apache-2.0` | https://github.com/rust-lang/log | Copyright (c) 2014 The Rust Project Developers | `5d15f86d12da` | Retain MIT/Apache-2.0 notice |
| `memchr` | `2.8.4` | `Unlicense OR MIT` | https://github.com/BurntSushi/memchr | Copyright (c) 2015 Andrew Gallant | `4566d79b1fa1` | Public domain / MIT notice |
| `multiversion_no_op` | `1.0.0` | `Apache-2.0 OR MIT` | https://github.com/hsivonen/multiversion_no_op | Copyright Mozilla Foundation | `743fb55ba31b` | Retain Apache-2.0/MIT notice |
| `proc-macro2` | `1.0.107` | `MIT OR Apache-2.0` | https://github.com/dtolnay/proc-macro2 | David Tolnay; Alex Crichton | `985e7ec9bb74` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `quote` | `1.0.47` | `MIT OR Apache-2.0` | https://github.com/dtolnay/quote | David Tolnay | `1fbf4db142a4` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `rustversion` | `1.0.23` | `MIT OR Apache-2.0` | https://github.com/dtolnay/rustversion | David Tolnay | `cf54715a573b` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `same-file` | `1.0.6` | `Unlicense/MIT` | https://github.com/BurntSushi/same-file | Copyright (c) 2017 Andrew Gallant | `93fc1dc3aaa9` | Build-time/host transitive; Unlicense/MIT |
| `scopeguard` | `1.2.0` | `MIT OR Apache-2.0` | https://github.com/bluss/scopeguard | Copyright (c) 2016-2019 Ulrik Sverdrup "bluss" and scopeguard developers | `94143f377251` | Retain MIT/Apache-2.0 notice |
| `simdutf8` | `0.1.5` | `MIT OR Apache-2.0` | https://github.com/rusticstuff/simdutf8 | Hans Kratz <hans@appfour.com> | `e3a9fe34e3e7` | Retain MIT/Apache-2.0 notice |
| `symphonia` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `5773a4c030a1` | MPL-2.0 notice + source availability for covered files |
| `symphonia-bundle-flac` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `c91565e180ae` | MPL-2.0 notice + source availability for covered files |
| `symphonia-bundle-mp3` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `4872dd6bb56b` | MPL-2.0 notice + source availability for covered files |
| `symphonia-codec-aac` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov; Kostya Shishkov | `4c263845aa86` | MPL-2.0 notice + source availability for covered files |
| `symphonia-codec-alac` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `8413fa754942` | MPL-2.0 notice + source availability for covered files |
| `symphonia-codec-pcm` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `4e89d716c015` | MPL-2.0 notice + source availability for covered files |
| `symphonia-codec-vorbis` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `f025837c309c` | MPL-2.0 notice + source availability for covered files |
| `symphonia-core` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `ea00cc4f79b7` | MPL-2.0 notice + source availability for covered files |
| `symphonia-format-isomp4` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `243739585d11` | MPL-2.0 notice + source availability for covered files |
| `symphonia-format-ogg` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `2b4955c67c1e` | MPL-2.0 notice + source availability for covered files |
| `symphonia-format-riff` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov; dedobbin | `c2d7c3df0e7d` | MPL-2.0 notice + source availability for covered files |
| `symphonia-metadata` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `36306ff42b9f` | MPL-2.0 notice + source availability for covered files |
| `symphonia-utils-xiph` | `0.5.5` | `MPL-2.0` | https://github.com/pdeljanov/Symphonia (`v0.5.5`, `6d533f26150953a882a6a111ebd13f0abf7129d5`) | Philip Deljanov <philip.deljanov@gmail.com> | `ee27c85ab799` | MPL-2.0 notice + source availability for covered files |
| `syn` | `2.0.119` | `MIT OR Apache-2.0` | https://github.com/dtolnay/syn | David Tolnay | `872831b642d1` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `thiserror` | `1.0.69` | `MIT OR Apache-2.0` | https://github.com/dtolnay/thiserror | David Tolnay | `b6aaf5339b57` | Retain MIT/Apache-2.0 notice |
| `thiserror-impl` | `1.0.69` | `MIT OR Apache-2.0` | https://github.com/dtolnay/thiserror | David Tolnay | `4fee6c4efc90` | Build-time proc-macro; retain MIT/Apache-2.0 notice |
| `unicode-ident` | `1.0.27` | `(MIT OR Apache-2.0) AND Unicode-3.0` | https://github.com/dtolnay/unicode-ident | David Tolnay | `a2c754d6c337` | Build-time proc-macro; retain MIT/Apache-2.0/Unicode-3.0 notice |
| `walkdir` | `2.5.1` | `Unlicense/MIT` | https://github.com/BurntSushi/walkdir | Copyright (c) 2015 Andrew Gallant | `b42e295b7452` | Build-time/host transitive; Unlicense/MIT |
| `winapi-util` | `0.1.11` | `Unlicense OR MIT` | https://github.com/BurntSushi/winapi-util | Copyright (c) 2017 Andrew Gallant | `c2a7b1c03c87` | Windows host only; Unlicense/MIT |
| `windows-link` | `0.2.1` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `f0805222e57f` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows-sys` | `0.45.0` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `75283be5efb2` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows-sys` | `0.61.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `ae137229bcbd` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows-targets` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `8e5180c00cd4` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_aarch64_gnullvm` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `597a5118570b` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_aarch64_msvc` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `e08e8864a60f` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_i686_gnu` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `c61d927d8da4` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_i686_msvc` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `44d840b6ec64` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_x86_64_gnu` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `8de912b8b8fe` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_x86_64_gnullvm` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `26d41b46a36d` | Windows host only; retain MIT/Apache-2.0 notice |
| `windows_x86_64_msvc` | `0.42.2` | `MIT OR Apache-2.0` | https://github.com/microsoft/windows-rs | Copyright (c) Microsoft Corporation | `9aec5da33152` | Windows host only; retain MIT/Apache-2.0 notice |
| `zlaf_symphonia_jni` | `0.1.0` | `MPL-2.0` | Local crate (`android/rust/zlaf_symphonia_jni`) | Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors | `local` | Isolated MPL-2.0 JNI wrapper; verbatim `LICENSE-MPL-2.0` shipped alongside source |
