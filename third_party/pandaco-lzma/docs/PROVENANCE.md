# Provenance

PandaCo LZMA is MIT-licensed (see LICENSE). It builds on components with
condition-free licences, listed here as a courtesy and an audit trail:

| Component | Source | Licence | Use in PandaCo |
|---|---|---|---|
| LZMA SDK 26.07 | 7-Zip / Igor Pavlov, lzma2607.7z, SHA-256 in docs/BASELINE.md | Public domain | Base encoder/decoder code under vendor/ (not shipped in this repo; re-fetch with scripts/fetch-sdk.sh) |
| LZMA specification | 7-zip.org, lzma-specification.7z | Public domain | Format reference + conformance test vectors |
| liblzma (XZ Utils 5.8.5) | tukaani-project/xz, release v5.8.5 | BSD Zero Clause (0BSD), per COPYING in the 5.8.5 tarball | Reference for reverse-engineering updates (docs/REVERSE-ENGINEERING.md). Adapted files, when any land, are listed individually below |

Explicitly NOT used: XZ Utils' GPLv2+ scripts (xzgrep/xzdiff/xzless/xzmore),
the GPL Autotools build system, and LGPL getopt_long.

## Adapted files

(none yet — first entries land with the v0.1 CLI / preset work)
