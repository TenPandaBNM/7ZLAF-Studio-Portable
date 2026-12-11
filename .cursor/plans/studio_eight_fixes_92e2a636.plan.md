---
name: Studio Eight Fixes
overview: "Comprehensive implementation blueprint for exhaustive encoder telemetry, Python-parity player provenance, sample-rate-scaled low-frequency spectrum bars 0–1, eliminating whole-UI refresh flashes/popup closures/focus theft, multi-stage online metadata search ranking, unified art/title hydration, external .7ZART sidecar cover pointers (desktop + Android SAF), and CD Ripper <Album Name> subfolders."
todos:
  - id: ui-refresh-focus-guard
    content: "#4: Eliminate periodic whole-UI refreshes (QSS re-polish, container setEnabled toggles, combo clear/rebuild) via UiRefreshGuard + diff-only poll gates across all screens"
    status: pending
  - id: spectrum-bins
    content: "#3: Scale FFT window dynamically with sample rate (4096 @ 48k up to 16384 @ 192k), fix CD playhead start_f=0 bug, and add DC removal + fractional-bin low-band integration in spectrum.cpp"
    status: pending
  - id: encoder-telemetry
    content: "#1: Add versioned zlaf_encode_progress_event_t ABI-safe callback in lib7zlaf + 25 Hz ring-buffered EncoderLogSink with Diagnostics/export parity"
    status: pending
  - id: player-provenance
    content: "#2: Restore full Python-parity mode_label + classic codec_line and format_size_metrics() two-line technical readout in PreviewWindow::display_track"
    status: pending
  - id: online-search
    content: "#5: Implement input sanitizer, Lucene escaping, 1100ms MusicBrainz token-bucket + 503 backoff, and deterministic weighted scoring across iTunes/MB/CAA"
    status: pending
  - id: metadata-hydrator
    content: "#6: Build shared MetadataHydrator with provenance priority and async generation tokens across CD Ripper, Single Track, and Batch Converter"
    status: pending
  - id: sidecar-art
    content: "#7: Implement validated .7zart sidecar output (same 7ZART binary format as embedded art), art_file JSON tag (omitting embedded 7ZART bytes when active), SHA-deduped writer, and desktop + single-query Android SAF sibling 7ZART decode"
    status: pending
  - id: cd-album-folder
    content: "#8: Create <output_root>/<SanitizedAlbumName>/ subfolder locked at rip start with Win32/POSIX path sanitizer, co-locating tracks, rip_log.txt, and cover.7zart sidecar"
    status: pending
isProject: false
---

# Studio: Eight Feature & Fix Engineering Plan

## Reconnaissance & Architectural Ground Truth

1. **Whole-UI Flashing, Dropdown Slamming & Focus Theft (#4)**:
   * Runtime symptom: Every few seconds across all Studio screens, all buttons visibly flash, open `QComboBox` dropdown popups close, and active `QLineEdit` / table cells lose focus.
   * Root cause: Periodic timers (the 100 ms `changed -> update_buttons()` tick, 5 s `DiscPage` optical drive poll, and theme/status sync paths in `apps/studio/zlaf_qt_window.cpp`, `zlaf_qt_styles.hpp`, and `zlaf_qt_media.cpp`) trigger whole-tree Qt widget invalidations—specifically redundant `setStyleSheet()` calls (which never short-circuit in Qt 6 and force recursive `unpolish()`/`polish()`, button backing-store repaints, and `Qt::Popup` dismissal), transient container/control `setEnabled(false) -> setEnabled(true)` cycles during polls, unconditional `QComboBox::clear()` + `addItems()`, and unguarded `setText()`.

2. **Spectrum Bars `0` and `1` Missing (#3)**:
   * `MediaController::on_spectrum_tick` in `apps/studio/zlaf_qt_media.cpp` caps `win_frames = 1024` (and forces `start_f = 0` on CD audio buffers). After removing DC bin `0`, logarithmic band edges + integer `std::lower_bound` in `src/spectrum.cpp` produce empty integer slices (`loBin >= hiBin`) for bars `0` and `1`. Furthermore, a static `4096` window would still starve bars `0` and `1` on `192 kHz` Hi-Res tracks ($\Delta f = 46.88\text{ Hz}$).

3. **Encoder Telemetry (#1)**:
   * `include/zlaf/zlaf_core.h` and `src/zlaf_encoder.cpp` currently emit only three coarse free-text stage strings via `zlaf_progress_cb`, deferring metrics until job completion.

4. **Player Encoding-Path / Provenance Display (#2)**:
   * Python reference provenance lives in `format_v5_decoded_mode_label` (`legacy/python_qt_preview/low_end_encoder.py`) and classic hero `codec_line` + `format_size_metrics()` (`legacy/python_classic/windows/src/7zlaf_player.py`). C++ `PreviewWindow::display_track` (`apps/studio/zlaf_qt_window.cpp`) currently truncates to `encoder_generation · encoder_mode` and omits bit-depth, channels, raw-vs-compressed byte metrics, compression ratio, and artwork source.

5. **Online Metadata Search First-Try Misses (#5)**:
   * Raw noisy filenames/tags hit APIs without sanitization, Lucene special-character escaping, MusicBrainz `1 req/s` (`HTTP 503`) rate-limiting, or client-side duration/official-release scoring; the first raw API hit wins.

6. **Inconsistent Auto-Fill of Art & Track Titles (#6)**:
   * **CD Ripper**, **Single Track**, and **Batch Converter** each run separate, uncoordinated tag/art/online population paths without shared provenance priority or async generation cancellation tokens.

7. **External `.7ZART` Sidecar Cover Art Pointer (#7)**:
   * Currently supports embedded `7ZART` + blind raw-image folder heuristics only. Requires an explicit `"art_file"` JSON metadata contract pointing to an external **`.7ZART`** file (`cover.7zart`) containing the exact `7ZART` binary container block that would otherwise be embedded inside the `.7ZLAF` file, omitting redundant embedded `7ZART` bytes inside each track when sidecar output is toggled on, deduplicating multi-album batch folders safely, and decoding the sibling `.7ZART` payload through the existing `7ZART` v1–v3 parser on both Desktop and Android SAF.

8. **CD Ripper `<Album Name>` Subfolder (#8)**:
   * Currently dumps tracks flat into `.../7ZLAF CD Rips` and only sanitizes individual track filenames, risking mid-rip folder drift if album text changes during extraction.

```mermaid
flowchart TD
  subgraph phase1 [Phase 1: UI Stability & DSP Foundation]
    F4[#4 Zero-Invalidation UiRefreshGuard]
    F3[#3 Rate-Scaled FFT & Fractional Low Bands]
  end
  subgraph phase2 [Phase 2: Encoder Telemetry & Player Provenance]
    F1[#1 Structured lib7zlaf Progress Events + LogSink]
    F2[#2 Python-Parity Player Provenance & Metrics]
  end
  subgraph phase3 [Phase 3: Search Ranking & Unified Hydration]
    F5[#5 Sanitized Multi-Stage Search & Scorer]
    F6[#6 Shared MetadataHydrator Across All 3 Screens]
  end
  subgraph phase4 [Phase 4: .7ZART Sidecar & CD Album Folders]
    F7[#7 External .7ZART art_file Contract Desktop + Android]
    F8[#8 Rip-Locked CD <Album Name> Subfolder]
  end
  F4 --> F6
  F5 --> F6
  F7 --> F8
  F1 --> F2
```

## Execution & Dependency Order

1. **#4 Zero-Invalidation UI Refresh & Focus Guard** (eliminates UI flashing, dropdown closures, and focus loss before touching forms in #6/#7/#8)
2. **#3 Rate-Scaled Spectrum Visualizer Fix** (isolated DSP + CTest fixtures; can proceed in parallel with #4)
3. **#1 Exhaustive Real-Time Encoder Telemetry**
4. **#2 Player Encoding-Path & Provenance Display (Python Parity)**
5. **#5 Online Metadata Multi-Stage Search & Deterministic Scorer**
6. **#6 Unified `MetadataHydrator`** (depends on #4 dirty/focus state + #5 ranked results)
7. **#7 External `.7ZART` Sidecar Cover Toggle & Cross-Platform `art_file` Pointer**
8. **#8 CD Ripper `<Album Name>` Subfolder** (reuses #7 `.7ZART` sidecar co-location + shared path-component sanitizer)

## Detailed Feature Specifications

### 1. Exhaustive Real-Time Encoder Telemetry (#1)

* **ABI-Safe C Event Contract (`include/zlaf/zlaf_core.h`, `src/zlaf_encoder.cpp`)**:
  * Preserve existing `zlaf_progress_cb` unchanged for CLI and external callers.
  * Add `zlaf_encode_phase_t` (`ZLAF_PHASE_PROBE`, `ZLAF_PHASE_CONFIG`, `ZLAF_PHASE_METADATA_ART`, `ZLAF_PHASE_STREAM`, `ZLAF_PHASE_VERIFY`, `ZLAF_PHASE_PUBLISH`, `ZLAF_PHASE_WARN`) and a versioned POD struct `zlaf_encode_progress_event_t` prefixed with `uint32_t struct_size`:
    * **Probe Phase**: source path / CD track number, container & source codec, input file size, `sample_rate`, `bits_per_sample`, `channels` / channel layout, `total_pcm_frames`, exact duration (`ms`), and decode/extraction backend name.
    * **Config & Header Phase**: target `.7ZLAF` container version (`V5` vs `V6`), provenance/lineage mode flags, profile/generation (`Potato`, `Standard`, `High`, `Experimental`), worker thread count, exact LZMA parameters (`level`/`preset`, `dict_size_bytes`, `lc`/`lp`/`pb`, match finder, filter chain), chunk/block byte size, and staging `.tmp` output path.
    * **Metadata & Artwork Phase**: injected tag count and key-value pairs, artwork mode (`embedded_7zart`, `sidecar_7zart_file`, `none`), artwork source (`embedded`, `folder`, `online`, `user`), `7ZART` version/codec metrics, source pixel dimensions (`width x height`), encoded `.7ZART` byte length, sidecar filename (when active), and serialized header/metadata/art byte offsets.
    * **Live Stream, Verify & Publish Phases** (emitted at chunk boundaries throttled to `>= 75 ms` plus `100%`): `pcm_frames_done`, `pcm_bytes_read`, `compressed_bytes_written`, live `compression_ratio` (`compressed / raw_pcm`), effective `bitrate_kbps`, `throughput_mb_s`, real-time speed factor (`realtime_x`), stage & cumulative `elapsed_ms`, source `pcm_crc32`, compressed `payload_sha256_hex[65]`, temp flush status, and atomic rename confirmation.

* **Non-Blocking Qt GUI Sink (`apps/studio/zlaf_qt_encoder_log.hpp/.cpp`)**:
  * Deep-copy transient `const char*` fields into owned `EncoderLogEntry` records inside the worker callback before returning, push into a thread-safe ring queue, and batch-flush on the GUI thread via a **40 ms (`25 Hz`)** `QTimer` using `QTextCursor::End` appends into a block-capped `QPlainTextEdit` (`maximumBlockCount(5000)`).
  * Mirror every formatted line directly to the Studio Diagnostics sink and exported `ZLAF Logs` files with zero widget focus disruption.

* **Verification**: CTest encode fixture asserting monotonic byte counters, ordered phase transitions (`PROBE -> CONFIG -> METADATA_ART -> STREAM -> VERIFY -> PUBLISH`), and non-empty CRC32/SHA-256 digests.

### 2. Player View Encoding-Path & Provenance Display — Python Reference Parity (#2)

* **Metadata & Decoder Probe Enrichment (`TrackMetadataInfo`, decoder/probe glue)**:
  * Populate all fields consumed by Python's `format_v5_decoded_mode_label` (`legacy/python_qt_preview/low_end_encoder.py`) and classic `codec_line` + `format_size_metrics()` (`legacy/python_classic/windows/src/7zlaf_player.py`):
    * `container_version` (`v1`–`v6`), full decoded `mode_label` (preserving complete encoder generation, preset/mode, and V5/V6 source-to-7ZLAF lineage chain instead of short-circuiting to `generation · mode`), `sample_rate_hz`, `bits_per_sample`, `channels`, `raw_pcm_bytes`, `file_total_bytes`, `compressed_audio_bytes`, `metadata_art_bytes`, `effective_kbps`, `compression_ratio_pct` / space-saved `%`, and artwork resolution provenance (`Embedded 7ZART v3 (142 KB)` vs `Sidecar 7ZART: cover.7zart (142 KB)`).

* **Two-Line High-Density Technical Readout (`PreviewWindow::display_track` in `apps/studio/zlaf_qt_window.cpp`)**:
  * **Primary `codec_line` label**: Full Python-parity format, provenance chain, and PCM spec (e.g., `7ZLAF v6 · <full mode_label & lineage> · 96.0 kHz / 24-bit / Stereo`).
  * **Secondary `audio_metrics_` `QLabel`**: Python `format_size_metrics()` parity readout showing compressed audio size vs raw PCM size, compression ratio / `%` saved, effective lossless bitrate (`kbps`), and metadata/artwork breakdown.
  * **Graceful Fallback**: On legacy `.7ZLAF` `v1`–`v4` or non-`.7ZLAF` files (`FLAC`, `WAV`, `MP3`, `M4A`), omit absent V5/V6 provenance tokens cleanly without dangling `·` separators.

* **Verification**: CTest golden-string parity suite comparing C++ formatter outputs character-for-character against Python reference outputs for V4, V5, V6, sidecar-`.7zart`, and standard FLAC/WAV fixtures.

### 3. Fix Broken Desktop Spectrum Visualizer Bars `0` and `1` (#3)

* **Sample-Rate-Proportional FFT Window & Playhead Alignment (`apps/studio/zlaf_qt_media.cpp`)**:
  * Replace the hardcoded `win_frames = 1024` cap in `MediaController::on_spectrum_tick` with sample-rate-proportional window sizing so frequency resolution stays $\Delta f \approx 10.7\text{–}11.7\text{ Hz}$ across standard and Hi-Res sample rates:

$$
N = 4096 \times \max\!\left(1,\; \operatorname{round}\!\left(\frac{f_s}{48000}\right)\right)
$$

  *(Yields $N = 4096$ at $44.1/48\text{ kHz}$, $N = 8192$ at $88.2/96\text{ kHz}$, and $N = 16384$ at $176.4/192\text{ kHz}$.)*

  * Fix the CD audio spectrum path where `start_f = 0` was hardcoded: anchor `start_f` to the active playhead frame offset (`std::clamp(playhead_frame - N / 2, 0LL, total_frames - N)`), zero-padding cleanly near track start/end when fewer than $N$ frames exist.

* **DC Offset Subtraction & Fractional-Bin Low-Band Energy (`src/spectrum.cpp`)**:
  * Compute and subtract the time-domain block mean $\mu = \frac{1}{N}\sum_{n=0}^{N-1} x[n]$ prior to multiplying by the Hann window, and force FFT power bin `P[0] = 0.0f` so true 0 Hz DC offset never excites bar `0`.
  * Replace integer `std::lower_bound` bin slicing with continuous fractional-bin integration across each band's frequency bounds $[f_{\text{lo}}, f_{\text{hi}}]$ mapped to continuous bin coordinates $k_{\text{lo}} = \max(1.0,\; f_{\text{lo}} N / f_s)$ and $k_{\text{hi}} = \min(N / 2.0,\; f_{\text{hi}} N / f_s)$:
    * If $k_{\text{hi}} - k_{\text{lo}} < 1.0$ (narrow sub-bass bands `0` and `1`), linearly interpolate power at band center $k_c = \frac{1}{2}(k_{\text{lo}} + k_{\text{hi}})$ between $\lfloor k_c \rfloor$ and $\lceil k_c \rceil$ (with $\lfloor k_c \rfloor \ge 1$).
    * Otherwise, integrate fractional boundary weights $(1 - \operatorname{frac}(k_{\text{lo}})) P[\lfloor k_{\text{lo}} \rfloor]$ and $\operatorname{frac}(k_{\text{hi}}) P[\lfloor k_{\text{hi}} \rfloor]$ plus interior bins, normalized by $(k_{\text{hi}} - k_{\text{lo}})$.
  * Audit bar loop bounds and `paintEvent` X-coordinate clipping rects to confirm index `0` and index `1` render with full width and margin parity on Windows and Linux.

* **Verification**: CTest synthetic sine-wave tests at **31.5 Hz** (excites bar `0`), **63 Hz** (excites bar `1`), and **1 kHz** across `44.1 kHz`, `48 kHz`, and `192 kHz` sample rates, plus a constant DC-offset buffer test (`x[n] = 0.3f`) asserting all bars stay `<= -80 dBFS`.

### 4. Eliminate Whole-UI Refreshes, Button Flashing, Dropdown Closures & Focus Theft (#4)

* **Root-Cause Audit & Elimination (`apps/studio/zlaf_qt_window.cpp`, `zlaf_qt_styles.hpp`, `zlaf_qt_media.cpp`, all pages)**:
  * Remove every redundant periodic `setStyleSheet()`, `setPalette()`, layout rebuild, container `setEnabled(false) -> setEnabled(true)` bounce, and unconditional `QComboBox::clear()` / `addItems()` from the 100 ms media/UI status timer, 5 s `DiscPage` drive poll, and `changed` signal slots.

* **Shared `UiRefreshGuard` Utility (`apps/studio/zlaf_qt_ui_guard.hpp`)**:
  1. **Stylesheet & Dynamic Property Idempotency (`setStyleSheetIfChanged`, `setDynamicPropertyIfChanged`)**:
     * Cache the last applied QSS string/hash per target widget (or `qApp`) and skip `setStyleSheet()` whenever identical—preventing Qt from destroying `QStyleSheetStyle`, flashing every `QPushButton`, and dismissing active `Qt::Popup` dropdowns.
     * Only call `style()->unpolish(w)` / `polish(w)` when a dynamic QSS property value genuinely transitions.
  2. **Popup-Safe Dropdown Synchronization (`syncComboItemsIfChanged`)**:
     * Compare the current `QComboBox` item texts/data list against the new list; if equal, return immediately (`no-op`).
     * If `combo->view()->isVisible()` or `combo->hasFocus()`, defer non-critical hardware/drive list refreshes until the popup closes so open dropdowns never slam shut mid-selection. Wrap actual updates in `QSignalBlocker` to prevent feedback cascades into `currentIndexChanged`.
  3. **Non-Blocking Hardware Polls & Diff-Only Enablement (`setEnabledIfChanged`)**:
     * Move optical drive enumeration / TOC reads off the GUI thread (or compare drive list + TOC signature before touching any UI). When the TOC signature matches `last_toc_signature_`, the 5 s `DiscPage` poll must execute **zero** widget mutations.
     * Never transiently disable parent pages or form containers during background polls; apply `setEnabledIfChanged(widget, enabled)` strictly to leaf action buttons whose state actually changed.
  4. **Editor Focus, Cursor & Dirty-State Protection (`setTextIfCleanAndUnfocused`)**:
     * Track per-field `user_dirty_` flags set strictly on `QLineEdit::textEdited` (human typing only) and cleared only on explicit track/disc unload or user reset.
     * Skip programmatic `setText()` / cell mutation whenever `edit->hasFocus()`, `user_dirty_` is true, `edit->text() == newValue`, or an editable `QTableWidget` is in `QAbstractItemView::EditingState`.
     * Gate `update_buttons()` on inactive `QStackedWidget` tabs, and switch Diagnostics log updates to incremental cursor appends rather than full document resets.

* **Verification**: Hold a `QComboBox` dropdown open for 30+ seconds and type continuously into `QLineEdit` and `QTableWidget` cells across Single Track, Batch Converter, CD Ripper, and Settings while audio is playing, CD polling is active, and a background encode is running—verifying **zero** button flashes, **zero** popup closures, and **zero** lost keystrokes.

### 5. Multi-Stage Online Metadata Search & Deterministic Ranking (#5)

* **Stage 1 — Query Normalization & Lucene Escaping (`src/online_lookup.cpp`)**:
  * Strip file extensions, leading track numbers (`^\s*\d{1,3}\s*[-._)]\s*`), rip tags (`[FLAC]`, `[24-96]`, `(Official Video)`, `(Remastered 2023)`), fold Unicode punctuation, split `feat.` / `ft.` credits cleanly, and escape all Lucene reserved characters (`+ - && || ! ( ) { } [ ] ^ " ~ * ? : \ /`).

* **Stage 2 — Wire Politeness, Rate Limiting & Two-Pass Cascade**:
  * Send a compliant `User-Agent: 7ZLAF-Studio/<version> ( https://github.com/TenPandaBNM )`, enforce a **1100 ms** token-bucket spacing on MusicBrainz/CAA requests, and retry **HTTP `503`** responses with jittered backoff (`1.5 s`, `3.0 s`) while querying Apple iTunes Search API (`entity=song`) as a fast secondary candidate source.
  * **Pass A (Structured Fielded Query)**: MusicBrainz `recording:"<clean_title>" AND artist:"<clean_artist>"` (`limit=15`, plus `release` hint when known) + structured iTunes query.
  * **Pass B (Token / Fuzzy Fallback)**: Executed only when Pass A produces no candidate above confidence threshold (`score < 0.62`); drops edition/album constraints and searches core title + primary artist tokens.

* **Stage 3 — Deterministic Candidate Scoring (`0.0`–`1.0`)**:
  * Score every candidate deterministically:
    * `0.35` normalized title similarity (Jaro-Winkler / token-set ratio)
    * `0.30` normalized artist similarity
    * `0.20` duration proximity ($\max(0,\; 1 - |\Delta t_{\text{ms}}| / 15000)$ against source PCM duration)
    * `0.15` album match, track-number match, and `status == "Official"` / studio `Album` release bonus
    * **Penalties**: `-0.35` for unrequested `karaoke`, `tribute`, `instrumental`, `8-bit`, `ringtone`, or `live` mismatches; `-0.15` for `Compilation` when an official studio `Album` candidate exists.
  * Check MusicBrainz `cover-art-archive.artwork == true` before requesting CAA `front-500` to avoid wasted 404 latency, falling back to high-res iTunes `artworkUrl100 -> 600x600bb` artwork when CAA has no cover.

* **Verification**: CTest unit fixtures with 15+ noisy real-world filenames, remaster tags, featuring artists, and karaoke/tribute decoy payloads asserting the canonical studio release ranks `#1` on the first try.

### 6. Unified `MetadataHydrator` Across CD Ripper, Single Track & Batch Converter (#6)

* **Shared Controller (`apps/studio/zlaf_qt_hydrator.hpp/.cpp`)**:
  * Replace fragmented screen-specific tag/art loading with one `MetadataHydrator` servicing **CD Ripper** (`DiscPage`), **Single Track**, and **Batch Converter** (`ConversionPage`).

* **Deterministic Provenance Priority**:
  * Track per-field and artwork provenance ranks:
    `Empty (0) < FilenameHeuristic (1) < FolderArtHeuristic (2) < EmbeddedTags / CdTextToc (3) < OnlineLookup (4) < UserEdited (5)`.
  * Note on folder artwork discovery: `FolderArtHeuristic` checks existing sibling `cover.7zart` (decoded via `lib7zlaf`'s `7ZART` reader) in addition to standard `cover.jpg` / `cover.png` / `folder.jpg` images when probing input directories.
  * Higher or equal fresh sources upgrade lower-ranked fields automatically; partial online hits with empty fields **never** blank out existing non-empty embedded/folder values; `UserEdited` fields (`FormFieldGuard` / `UiRefreshGuard` dirty state) are **never** overwritten automatically.

* **Async Generation Token Isolation**:
  * Assign a monotonically increasing `uint64_t generation_id` per input slot / disc session. Every async tag probe, online metadata search, and cover-art download captures its `generation_id` and discards stale callbacks if the user changed files, cleared the batch, or swapped discs before completion.

* **Verification**: Load files with embedded tags, sidecar/folder images, bare filenames, and simulated CD TOCs across all three encoding tabs; verify consistent immediate local fill followed by non-destructive async online enrichment on every screen.

### 7. External `.7ZART` Sidecar Cover Art Toggle & Cross-Platform `art_file` Pointer (#7)

* **Exact Binary Format & Container Contract (`lib7zlaf` + Android Kotlin)**:
  * **Byte-for-Byte `.7ZART` Equivalence**: When the external album art toggle is enabled, the standalone sidecar file written next to the encoded `.7ZLAF` files **must** be encoded into the exact `.7ZART` binary container format (`7ZART` magic header, version, dimensions/pixel metadata, and LZMA-compressed artwork payload—identical byte-for-byte to the `7ZART` block that `src/zlaf_encoder.cpp` would otherwise embed inside the `.7ZLAF` container), saved with the `.7zart` file extension (e.g., `cover.7zart`).
  * Add optional flat JSON string field `"art_file"` in the `.7ZLAF` metadata header block pointing to that sibling `.7zart` filename (e.g., `"art_file": "cover.7zart"`).
  * Enforce identical basename validation in C++ (`zlaf_validate_art_filename`) and Android Kotlin (`ArtFileValidator.isValidBasename`):
    * Non-empty, `<= 128` UTF-8 bytes, **zero** `/` or `\` separators, **zero** `..` substrings, **zero** `:` drive/URI characters or control bytes (`< 0x20`), not `.` or `..`, and case-insensitive extension `.7zart` (optionally permitting legacy `.jpg`/`.jpeg`/`.png`/`.webp` read-fallback if encountered, while the encoder strictly emits `.7zart`). Any path-traversal or invalid basename violation rejects `"art_file"` immediately without touching the filesystem.

* **Encoder UI Toggle, `7ZART` Serialization & Output Deduplication (`QSettings` `conversion/sidecar_cover_art`, default `false`)**:
  * Expose a persistent **Save external `.7ZART` cover art file next to encoded tracks** toggle synchronized across Single Track, Batch Converter, CD Ripper, and Settings.
  * **When Enabled**:
    1. Run the source cover image through the exact same `7ZART` encoder routine used for embedded artwork to produce the serialized `7ZART` binary buffer (or pass through an already-valid `7ZART` block verbatim without redundant re-encoding when source artwork is already `7ZART` at matching settings).
    2. **Atomic Write & Multi-Album Deduplication**: Default filename is `cover.7zart` written atomically (`QSaveFile` / `.tmp` + rename) into the target output directory. Before encoding/writing on subsequent tracks in the same folder, cache/compare the source image SHA-256 (or resulting `7ZART` payload SHA-256 against an existing `cover.7zart` on disk):
       * If identical (same album run), reuse `cover.7zart` directly without re-running `7ZART` LZMA compression or rewriting disk bytes.
       * If `cover.7zart` already exists with a *different* artwork payload (e.g., a flat Batch Converter output folder receiving tracks from multiple albums), write `<sanitized_album>_cover.7zart` so different albums never overwrite each other's `.7ZART` sidecar.
    3. Record `"art_file": "<written_basename>.7zart"` in each track's `.7ZLAF` JSON metadata block and **omit embedded `7ZART` bytes inside the `.7ZLAF` file (`0` embedded art bytes)** so artwork is stored once per album folder and players actively follow the `.7zart` pointer.
  * **When Disabled**: Embed the `7ZART` block directly inside each `.7ZLAF` file as before and omit `"art_file"`.

* **Cross-Platform `.7ZART` Sidecar Resolution & Decoding Precedence**:
  1. Embedded `7ZART` payload inside the `.7ZLAF` container (when `embedded_art_bytes > 0`).
  2. Validated `"art_file"` sibling `.7zart` file inside the `.7ZLAF` file's parent directory—verified for `7ZART` magic bytes + bounded file size cap (e.g., `<= 32 MB`) and decoded through the **exact same `7ZART` v1–v3 decoder** already used for embedded `7ZART` blocks!
  3. Folder heuristic fallback: check sibling `cover.7zart` first (decoding via `7ZART` parser), followed by legacy raw `cover.jpg`, `cover.png`, `folder.jpg`, `front.jpg`.
  * **Desktop (`lib7zlaf` / Studio on Windows & Linux)**:
    * Expose/reuse a standalone helper (`zlaf_decode_7zart_buffer` / `zlaf_decode_7zart_file`) wrapping the existing internal `7ZART` block decoder so embedded `7ZART` slices and standalone `.7zart` sidecar files share 100% of parsing, bounds-checking, and pixel reconstruction code.
    * Resolve `QDir(trackFileInfo.absolutePath()).filePath(art_file)` and verify canonical parent-directory containment before reading and decoding `cover.7zart` into `QImage` / `QPixmap`.
  * **Android (`android/.../zlafplayer`)**:
    * Reuse the Android player's existing `7ZART` v1–v3 parser directly on the `InputStream` / bounded byte array opened from the sibling `.7zart` `Uri` into an Android `Bitmap` (caching decoded bitmaps in an LRU cache keyed by `(parentDocId, art_file)` so playing consecutive tracks in the same album decodes `cover.7zart` only once).
    * **Folder / Tree Queue (`ACTION_OPEN_DOCUMENT_TREE`)**: Store `(treeUri, parentDocumentId)` on queued items and resolve `"art_file"` (e.g., `cover.7zart`) via a **single** `ContentResolver.query` on `DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocumentId)` (avoiding $O(N)$ `DocumentFile.listFiles()` IPC overhead), then open the matched child URI via `DocumentsContract.buildDocumentUriUsingTree(treeUri, childDocId)` and feed it to the `7ZART` decoder.
    * **Single-File SAF URI (`ACTION_OPEN_DOCUMENT`)**: Catch absence of parent tree permissions cleanly without `SecurityException`, attempt `MediaStore` fallback if applicable, and degrade gracefully to the default cover placeholder (documenting single-URI SAF scope for external `.7zart` sidecars in `android/README.md`).

* **Verification**:
  * CTest byte-identity assertion verifying that the standalone `cover.7zart` written with `sidecar_cover_art = true` is **byte-for-byte identical** to the embedded `7ZART` block produced with `sidecar_cover_art = false` for the same input image and settings.
  * CTest path-traversal & malformed-header rejection tests (`../cover.7zart`, `C:\cover.7zart`, `sub/cover.7zart`, truncated/corrupt `7ZART` magic bytes, NUL bytes).
  * End-to-end encode + playback cover display smoke test across Windows, Linux, and Android folder-tree queues.

### 8. CD Ripper Automatic `<Album Name>` Subfolder Creation (#8)

* **Strict Cross-Platform Path-Component Sanitizer (`zlaf_sanitize_path_component`)**:
  * Strip/replace `< > : " / \ | ? *` and ASCII control characters (`0x00`–`0x1F`, `0x7F`) with `_`, collapse repeated whitespace, and strip leading spaces plus **all trailing spaces and trailing periods `.`** (required for Windows NTFS/Win32 directory creation).
  * Guard case-insensitive Windows reserved device stems (`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`, and superscript variants) by prefixing `_` (e.g., `_CON`).
  * Truncate cleanly on UTF-8 codepoint boundaries at `120` characters.
  * **Fallback & Multi-Disc Naming**: If the sanitized album title is empty, use `Unknown Album (<DiscID>)` (or `Unknown Album (YYYYMMDD-HHMMSS)` when DiscID is absent). If `disc_number > 1` or `disc_total > 1` and the album title does not already mention the disc number, append ` (Disc N)`.

* **Rip-Job Folder Snapshot & File Co-Location (`DiscPage`)**:
  * Persist the user's root CD rip folder in `QSettings` (`cd_ripper/output_root`, default `<Music>/7ZLAF CD Rips`).
  * At the instant **Start Rip** is clicked, snapshot and freeze `rip_job.album_output_dir = QDir(output_root).filePath(sanitized_album_name)` inside the worker job context (creating it via `QDir::mkpath`) so mid-rip UI edits or late lookups cannot split tracks across directories.
  * Co-locate all finished `.7ZLAF` tracks, `rip_log.txt`, and external `.7ZART` sidecar cover art (`cover.7zart` when `#7` is enabled) directly inside `rip_job.album_output_dir`, reusing the folder cleanly on re-rips.

* **Verification**: CTest sanitizer matrix (`AC/DC: Back in Black?`, `CON`, `Album... `, blank title, multi-disc, Unicode CJK/emoji) + full CD rip smoke test verifying `<Default Output>/<Album Name>/` contains tracks, `rip_log.txt`, and `cover.7zart`.

## Primary File Map

| Item | Target Files |
| ----- | ----- |
| **#1 Encoder Telemetry** | `include/zlaf/zlaf_core.h`, `src/zlaf_encoder.cpp`, `apps/studio/zlaf_qt_encoder_log.hpp/.cpp`, `apps/studio/zlaf_qt_window.cpp`, `tests/cpp/test_lib7zlaf.cpp` |
| **#2 Player Provenance** | `apps/studio/zlaf_qt_window.hpp/.cpp`, `apps/studio/zlaf_qt_media.hpp/.cpp` (`TrackMetadataInfo`), decoder probe glue, CTest parity suite |
| **#3 Spectrum Bars 0–1** | `src/spectrum.cpp`, `apps/studio/zlaf_qt_media.cpp`, `tests/cpp/test_lib7zlaf.cpp` (or dedicated `test_spectrum.cpp`) |
| **#4 UI Refresh & Focus Guard** | `apps/studio/zlaf_qt_ui_guard.hpp` (new), `apps/studio/zlaf_qt_window.cpp`, `apps/studio/zlaf_qt_styles.hpp`, `apps/studio/zlaf_qt_media.cpp`, `DiscPage`, `ConversionPage` |
| **#5 Online Search Ranking** | `src/online_lookup.hpp/.cpp`, `apps/studio/zlaf_qt_media.cpp`, CTest ranking fixtures |
| **#6 Unified Hydrator** | `apps/studio/zlaf_qt_hydrator.hpp/.cpp` (new), `DiscPage`, `ConversionPage`, `apps/studio/zlaf_qt_media.cpp` |
| **#7 Sidecar `.7ZART` (`art_file`)** | `include/zlaf/zlaf_core.h`, `src/zlaf_encoder.cpp`, `src/zlaf_decoder.cpp` (shared `7ZART` buffer/file reader), `apps/studio/zlaf_qt_window.cpp`, `android/app/src/main/java/com/github/tenpandabnm/zlafplayer/...` (`QueueStore.kt`, `7ZART` sidecar SAF decoder + LRU cache), `android/README.md` |
| **#8 CD `<Album>` Subfolder** | `include/zlaf/zlaf_core.h` / path sanitizer utility, `apps/studio/zlaf_qt_window.cpp` (`DiscPage`), CTest sanitizer tests |

## Non-Negotiable Constraints & Guardrails

* **ABI Backwards Compatibility**: Keep `zlaf_progress_cb` intact alongside `zlaf_encode_progress_event_cb`.
* **Zero Path Traversal & Strict `7ZART` Validation**: Reject any `"art_file"` value containing path separators, `..`, drive letters, or URI schemes in both C++ and Kotlin before any filesystem/SAF call, and validate `7ZART` magic headers + size caps before LZMA decompression.
* **Toolbar & Toolchain Pins Unchanged**: Maintain current `liblzma >= 5.8.5` floor and existing Qt target constraints without regressing desktop or Android packaging.
