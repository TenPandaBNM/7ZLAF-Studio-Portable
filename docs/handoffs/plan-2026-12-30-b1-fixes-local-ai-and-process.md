# Plan — 30 Dec 2026: b1 fixes, local AI stack, and process corrections

Built from: (1) PandaBot's full test of v0.0.7.0-b1 and Ace's call (transcribed locally, see below),
(2) previously discussed changes from 29–30 Dec, and (3) Antigravity's latest handover
(`docs/handoffs/2026-12-30-v0.0.7.0-b1-push-and-draft.md`, 12:11 GMT, master @ f2a4543).
Nothing in this plan is approved for implementation until Benjamin says so, item by item.
Publishing, GitHub comments and issue closures remain gated on his explicit approval.

---

## Part A — 7ZLAF v0.0.7.0-b1 fix plan (target: b2)

### P0 — Ace's blockers (from the call transcript, large-v3, speaker-labelled)
1. **Headphone output locks up the entire application.** Reproduced live on the call.
   Ace cannot test further until this is fixed. Investigate the output-device switch path
   (device enumeration / WASAPI open on headphone endpoints) — PandaBot's tests used the
   G435 and never hit it, so reproduction needs a wired/USB headphone output.
2. **UI stops updating** (Ace: interact once, then nothing updates; play button never
   updates; output-section click sometimes shows no panel; Settings sometimes won't open).
   Not reproduced on PandaDesk-V3 in two test passes, with or without playback. Treat as
   related to P0 until proven otherwise: check whether the UI thread blocks on the audio
   device path. Ace's crunchy/clicking audio may share the same root (buffer/device handling).

### P1 — Playback correctness (PandaBot full test, 30 Dec)
3. **OGG Vorbis, Opus and AIFF fail** with Media Foundation `0xC00D36C4`, including real
   files (XG "WOKE UP" from D:\OGGs). OGG conversion fails the same way. Route these
   formats away from Media Foundation or bundle decoders.
4. **End-of-track stall**: track ends, app stays "Playing", no auto-advance. Confirmed.
5. **Legacy/V7 .7ZLAF fixtures stuck** at "Playing" 0:00/0:00.
6. Stale Now Playing after playback errors; MP3/AIFF queue Length shows "—";
   ~15 s decode delay on large M4A.

### P2 — Library views to Benjamin's spec (given 13:09 GMT, 30 Dec)
7. **Music**: full-screen list of every track grouped by album, art to the left.
   (Currently: clipped album grid + partial list, black overlay glitch.)
8. **Album**: album art grid. (Currently partial: clipped/pixelated tiles, blue
   placeholders, duplicate "Unknown Album".)
9. **Artist**: artist names grid → click artist → their albums. (Currently: same album grid.)
10. **Genre**: genre names grid → click genre → its albums. (Currently: same album grid.)
11. **Playlist**: page displaying all playlists. (Currently: same album grid.)
12. **Search must filter the list** ("Messy" returned an empty state, list unfiltered).

### Verification protocol for the fix build
- Re-run PandaBot's full format matrix (synthetic + real tracks) **unmuted** this time —
  the b1 test was muted, so Ace's audio clicking was never verified either way.
- Headphone-output reproduction test is the P0 gate: no fix is "done" without it.
- Network share `\\PANDAHEXV1\Music` test still outstanding — needs access granted or
  files copied locally.
- Ace retest on his hardware before any publish decision.

### Release decisions (Benjamin's, from the handover's open items)
- The verified b1 **draft stays draft**. Recommended: supersede it with a b2 containing
  P0–P2 rather than publishing b1 as-is; final call is Benjamin's.
- **Linux stays Flatpak-only** — Antigravity's portable-formats analysis (handover §
  "Portable Linux Formats") recommends this: Flatpak passes the strict gate 0/74
  consistently; AppImage mutation/signing empirically still trips `Wacatac.B!ml`;
  per-release WDSI is manual and per-hash; hosting outside the gate violates AI_RULES.
  Only revisit **Option 1 (deterministic `.tar.xz`, uninstaller kept outside the
  archive, gated 0/74 before adding to the pipeline)** if real user demand appears.
- Issue verify-then-close sweep (#52/#69/#70/#73/#74/#75 and #76–#86) still pending
  Benjamin's approval; nothing posted or closed.
- WDSI submission `ad522795…` for the old AppImage: final determination still pending;
  the existing mail watch continues.

---

## Part B — Local AI / transcription stack (from today's work)

### Current state (all on F:, per Benjamin's "all models to F:" instruction)
- `F:\Models\whisper\faster-whisper-large-v3` — model (3.09 GB), run via
  `F:\Python312` + venv `F:\Models\whisper\venv`.
- `F:\Models\scribecrate` — ScribeCrate (hwdsl2), the faster-whisper wrapper from the
  LTT video "I Replaced a $6000 Subscription with Local AI". Runs locally via
  `api_server.py` in the venv (wrapper scripts now in `F:\Models\whisper\`);
  OpenAI-compatible endpoint on `127.0.0.1:9000`, Swagger UI at `/docs` — that is its
  only UI; LTT drove it from Airtable automation.
- Docker route for ScribeCrate does **not** accept a local model path
  (`WHISPER_MODEL` must be a fixed name) — local route is the working one. Docker
  Desktop is updated to **4.103.0** and healthy if the Docker route is retried with
  `WHISPER_MODEL=large-v3` + pre-seeded cache.
- Re-running the Ace call through ScribeCrate produced a transcript **byte-identical**
  to direct faster-whisper large-v3 — the wrapper adds the API, not accuracy.

### Rules and known limits
- **GPU**: only the RTX 4070 Ti. Benjamin's "GPU 1" is the Windows numbering; CUDA sees
  it as **index 0** (`CUDA_VISIBLE_DEVICES=1` = zero devices). All scripts must use 0.
- **Diarization does not separate these speakers**: sherpa-onnx with 2 speakers forced
  still labelled everything SPEAKER_00 (Ace talks in long stretches; Benjamin's replies
  are 1–2 words inside the same segments). Working practice: deliver the plain
  transcript plus a **content-labelled** version (AceHercules1196 / TenPandaBNM),
  flagged where tentative. Do not present diarized output as speaker-accurate.
- Standard pipeline for future recordings: extract audio → large-v3 on the 4070 Ti →
  timestamped transcript → content-labelled copy → summary of action points.

### Scheduled
- **Strata** (the MoE local-LLM engine from LTT's RTX Spark video; tiers experts across
  VRAM/RAM/SSD) — download to `F:\Models` scheduled **Thu 31 Dec ~08:30**, download
  only, no install/run until Benjamin asks.

---

## Part C — Process corrections

### C1. Antigravity quota reporting — fix the handover (Benjamin's catch, 30 Dec)
The latest handover's quota snapshot (§6) only reports the **5-hour** limits
(Gemini 73%, Other 100%) and computes effective remaining from those alone
(73 + 0.25 × 100 = 98.0). Antigravity has **four** limits, not two:

| Pool | 5-hour limit | Weekly limit |
|---|---|---|
| Gemini models | must be reported | **missing — must be reported** |
| Other/third-party models | must be reported | **missing — must be reported** |

Required changes (routine doc + handoff template + the `.agents` rule):
1. Every handover quota snapshot lists **all four** percentages and both reset times
   (5-hour and weekly, per pool).
2. Effective remaining is computed per window with Benjamin's weighting
   (Gemini % + 0.25 × Other %), and the **binding figure is the lower of the
   5-hour effective and the weekly effective** — a healthy 5-hour pool must not mask
   a nearly-spent weekly pool.
3. The low-quota handoff rule (hand coding to Muse at effective ≤ 15, resume above
   15) applies to that binding figure, not the 5-hour figure alone.
4. PandaBot verifies the four numbers in each handover it reviews and flags any
   handover that reports only two.

### C2. MXC sandbox is now OFF (Benjamin, 30 Dec)
Direct writes to F: work. Downloads + Explorer cut/paste is retired as the default
route; keep using it only if a direct write is refused. Approval gates are unchanged:
nothing posted, closed, pushed, published, sent or deleted without Benjamin's word.

### C3. Still outstanding from the Muse-over-Antigravity routine (29 Dec)
- Benjamin to paste the adoption prompt (`antigravity-prompt.txt`) into Antigravity.
- Cadence/autonomy choice for the routine is still his to make.
- Routine files in the repo remain uncommitted until he approves committing them.

---

## Order of work (proposed)

1. Benjamin approves this plan (or edits it).
2. Pass Part A (P0 first) to Antigravity as the b2 brief, with the C1 quota-reporting
   fix included in the same instruction so its next handover is compliant.
   **Antigravity must execute the brief via `/swarm`** (parallel workers, as in the
   12:11 handover) — not single-threaded. P0, P1 and P2 are separate workstreams the
   swarm can run concurrently, with one verifier pass over the combined result.
3. PandaBot verifies the fix build against the Part A protocol, including the
   headphone-output gate, then Ace retests.
4. Benjamin decides: publish b2 / hold; Flatpak-only confirmed or `.tar.xz` trial;
   issue closures.
5. Part B runs in the background meanwhile (Strata download 31 Dec 08:30).
