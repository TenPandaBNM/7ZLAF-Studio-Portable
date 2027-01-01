# Roadmap

- [x] Verify and pin SDK 26.07 (SHA-256 in docs/BASELINE.md)
- [x] Build pristine SDK LzmaUtil baseline + round-trip OK; spec vectors: a.lzma decodes byte-exact, bad_corrupted.lzma rejected
- [x] Bench harness (preliminary, 30 Dec 2026): local corpora binary.tar/code.tar, median-of-5 — first report in bench/results/2026-12-30-preliminary.md (SDK baseline vs local xz 5.4.5). Silesia download failed; protocol needs trimming (full run hit 20-min timeout on code.tar); Benjamin's own test files still to add
- [x] Build XZ Utils 5.8.5 from source for fair comparison — done 30 Dec 2026, at build/xz-5.8.5/bin/xz (source tarball from tukaani-project GitHub release v5.8.5, SHA-256 753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2)
- [ ] `include/pandaco/pandaco.h` API draft + streaming wrapper over SDK encoder/decoder — API draft written 30 Dec 2026; streaming wrapper still to do
- [ ] CLI v0.1: -z -d -t, presets -0..-9, --json stats, strict flag checking
- [ ] Safety tests T1-T3 + ASan/UBSan CI
- [ ] First honest benchmark report — publish numbers even if we lose
- [ ] GitHub repo creation — SUPERSEDED 30 Dec 2026 evening: Benjamin first chose "keep it local until v0.1 benchmarks", then reversed it the same evening: **public repo now** (TenPandaBNM/PandaCo-LZMA), plus reverse-engineering liblzma's updates into PandaCo (docs/REVERSE-ENGINEERING.md), and working on the project with Ace/AceBot. Local first commit dfc58bb (amended, corpora excluded). Connector create_repository failed 403 (GitHub App can't create repos); creation handed to the browser signed in as Benjamin.
- [ ] MT LZMA2 encode/decode scaling work
- [ ] Optimal-parsing encoder (the ratio work)
