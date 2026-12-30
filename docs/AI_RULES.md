AI RULES
========

Repository workflow
-------------------
- Keep PR #7 preview work on UI-Upgrade. Do not modify or merge master unless the maintainer explicitly requests it.
- Use Gemini 4 Carbon for implementation work when the maintainer requests Carbon 4. Do not claim a model was used unless it actually was.
- Keep experimental previews separate from the stable player. Preserve existing saved settings and explicitly selected encoder backends when changing new-install defaults.

Release packaging
-----------------
- Windows: publish an MSI installer as the primary download.
- If providing a second Windows download, build an NSIS .exe installer. Do not substitute a portable ZIP.
- Do not upload ZIP release assets. Remove the previously uploaded Windows ZIPs, including beta4, as requested by the maintainer.
- Linux: publish a matching .flatpak (plus 7ZLAF-Studio-Uninstall.sh) for every beta release. Starting in v0.0.7.0-b1, Linux releases are Flatpak-only — do not build, gate, or upload an AppImage release asset (historical releases <= v0.0.6.2-b5 and v0.0.6.1 retain their historical notes).
- These packaging requirements apply to beta4 as well as beta5 and future betas.
- Build historical Flatpaks from that release's original source or verified frozen Linux payload. Never rename a newer build to make it look like an older beta. If an exact historical package cannot be produced, state that explicitly and link to a correctly versioned release instead.
- Keep app version, About text, change history, installer identity, filenames and release notes consistent. Increment MSI's numeric ProductVersion for new betas so older beta installations can upgrade.
- Upload the latest verified packages and link them from PR #7 when requested. Update current release notes and PR download links when asset formats change.
- Verify uploaded package sizes and SHA256 digests against the local artifacts. Do not claim a draft or local-only package is publicly downloadable.

Linux and audio behavior
------------------------
- Target native Wayland for the Qt preview. Do not add X11 or XWayland fallback.
- Never silently switch audio outputs or claim shared output is bit-perfect. Require exact native hardware routing and format checks for exclusive/bit-perfect output.
- Keep TLS certificate verification enabled. Report external metadata/verification service failures honestly; do not bypass certificate checks to make a lookup or rip appear successful.
- Keep CD auto-load and automatic online metadata/artwork separately configurable. Loading a CD must never automatically start playback.
- CD auto-load controls only the Media Player queue, not ripper detection or lookup. Direct CD playback belongs in Media Player, with settings under Playback > CD Playback.
- Share inserted-disc metadata/artwork between ripper and player, propagate manual ripper corrections to matching queued tracks, and discard that disc's cached data and late lookups on ejection without deleting completed outputs.
- Preserve manual metadata/artwork choices against late automatic lookup results. Provide manual online selection for CD, single-track and batch conversion.
- Keep Secure/Fast CD reading choices and independent C2/CTDB controls explicit. Never conceal unreadable audio or publish failed verified rips as successful.
- Preserve lossless PCM verification and metadata/artwork when using parallel or single-worker encoding and direct .7ZLAF CD output. Ripped filenames must use resolved track titles when available.
- Scan audio outputs on launch without prompting for existing devices. Offer Yes/No selection for newly connected outputs, preserve the current route on No, and never silently switch.

V6 encoder modes
----------------
- Use the exact labels V6 - Standard (8 Threads mode), V6 - Potato (1 Thread Mode), V6 - High (1/2 CPU Mode), and V6 - Experimental (ALL THE THREADS).
- Potato retains the existing Low-End Compatible algorithm; it is not the parallel encoder restricted to one worker. Standard replaces Low-End V5 Parallel.
- High targets half the detected logical CPU threads (minimum one); Experimental targets all of them. Prefer available HWI data and explicitly document the fallback. Preserve memory safety and expose resource clamping; thread budgets are not guaranteed measured CPU utilization.

Verification and disclosure
---------------------------
- Validate the exact release artifacts, not just source code. Test Windows and Linux paths affected by a change and report skips and failures accurately.
- Smoke-test Linux Flatpaks in an isolated installation on native Wayland without replacing unrelated user installations.
- Test MSI lifecycle/upgrade behavior in a disposable Windows environment when applicable. Distinguish product failures from test-harness failures and disclose checks that did not run.
- Keep physical Bazzite headphone/DAC and optical-drive acceptance limitations explicit. Mock tests and a short successful stream do not prove real hardware bit-perfect output.
- Do not upload private audio, credentials or hardware/benchmark reports. Publish only intended release artifacts and reviewed notes.
