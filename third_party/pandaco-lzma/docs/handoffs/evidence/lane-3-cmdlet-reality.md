# Lane 3 — Cmdlet reality pass (`pandaco` 0.0.4-alpha, Windows)

- **Date**: 2026-12-31
- **Base commit**: `e277134` (`0.0.4-alpha: hi-res banner, AceBot fault fixes, Windows UTF-8 console fix`) + copied `F:\PandaCo-LZMA\src\logo_ascii.h` (76-line banner with `\x1b[0m\n` SGR reset)
- **OS**: Microsoft Windows NT 10.0.26300.0
- **Shell**: Windows PowerShell 5.1.26100.10248 (+ `cmd.exe` control checks and Win32 ConPTY for real-TTY checks)
- **Compiler**: MSVC 19.44.35230.0 (`F:\BuildTools`), CMake (`F:\cmake\bin\cmake.exe`), NMake Makefiles, `Release`
- **Build isolation**: `%TEMP%\pandaco-lane3-work` (cloned from `F:\PandaCo-LZMA` branch `main`), binary copied to `%TEMP%\pandaco-lane3-bin`, tests run in `%TEMP%\pandaco-lane3-test\cwd`. No source/build files in `F:\PandaCo-LZMA` were modified.

---

## Summary matrix

| # | Scenario | Result | Key finding |
|---|----------|--------|-------------|
| 0 | Isolated build (`fetch-sdk.ps1` + MSVC Release) | **PASS** | `fetch-sdk.ps1` resolved `C:\WINDOWS\system32\tar.exe` (no `7z.exe` on `PATH`), succeeded with exit `0`. MSVC Release built cleanly with 0 warnings, exit `0`. |
| 1 | Invocation from `PATH` | **PASS** | `where.exe pandaco` and `(Get-Command pandaco).Source` both resolved to `%TEMP%\pandaco-lane3-bin\pandaco.exe`; all subsequent tests invoked plain `pandaco`. |
| 2 | Paths with spaces | **PASS** | `"Dir With Spaces\Panda Notes (2026).txt"` compressed, `-t` tested, and `-d` decompressed with matching SHA-256. |
| 3 | Files in another directory | **PASS** | Relative sibling (`..\sibling\data.bin`), nested (`nested\deep\item.txt`), and absolute path all wrote `.lzma` next to the target (not in CWD) and round-tripped byte-exact. |
| 4 | `-d` without `.lzma` suffix | **PASS (with 2 UX caveats)** | Clear refusal (`unknown suffix (expected .lzma); use -c`, exit `1`). Caveat A: uppercase `.LZMA` is also rejected (case-sensitive `strcmp` on Windows). Caveat B: following `; use -c` naively in PowerShell 5.1 (`pandaco -d -c payload.dat > ps_out.txt`) corrupts output into UTF-16LE with BOM (`FF FE`, 132 bytes vs 65 bytes); `cmd.exe /c` redirection is byte-exact. |
| 5 | `--json` into a pipe | **PASS (with 2 caveats)** | Pipe auto-suppresses banner without `--no-banner`; `ConvertFrom-Json` parses cleanly; Windows backslashes are escaped as `\\`. Caveat A: in PowerShell 5.1, `2> file` wraps `-c --json` stderr in a `NativeCommandError` `ErrorRecord`, breaking `ConvertFrom-Json` (raw `cmd.exe` stderr is clean JSON). Caveat B: on a real unpiped TTY, `--json` still prints the 76-line banner above the JSON line unless `--no-banner` is passed. |
| 6 | `-` stdin/stdout in PowerShell 5.1 | **FAIL (PowerShell 5.1 limitation) / PASS (`cmd.exe` control)** | PowerShell 5.1 corrupts native binary pipes and `>` redirection with UTF-16LE BOM `FF FE` + U+FFFD (`FD FF`) replacement characters and unrolls `byte[]` into decimal ASCII lines. `cmd.exe` OS handle redirection proves `pandaco.exe`'s `_O_BINARY` stdin/stdout is byte-exact. |
| 7 | No-clobber refusal on existing output | **PASS (message clear; banner buries it in TTY)** | Non-TTY prints 1 clean stderr line and exits `1`. In a real TTY (ConPTY), the 76-line (95 KB) ANSI banner prints to stdout *before* the 1-line refusal prints to stderr. |

---

## 0. Isolated build

### `scripts\fetch-sdk.ps1`
```powershell
Set-Location "$env:TEMP\pandaco-lane3-work"
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\fetch-sdk.ps1
```
Output (exit `0`):
```text
OK: SDK 26.07 + specification verified and extracted under vendor/
EXIT:0
```
Tool resolution check (`Get-Command 7z.exe, tar.exe -ErrorAction SilentlyContinue`):
```text
Name    Source
----    ------
tar.exe C:\WINDOWS\system32\tar.exe
```
`tar.exe` extracted both `.7z` archives cleanly on this Windows 11 host; no fallback to `C:\Program Files\AMD\CIM\Bin64\7z.exe` or `F:\Docker\Program\7zr.exe` was needed.

### MSVC Release build
```powershell
Set-Location "$env:TEMP\pandaco-lane3-work"
cmd.exe /c 'call F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && F:\cmake\bin\cmake.exe -S . -B build/cli -DCMAKE_BUILD_TYPE=Release && F:\cmake\bin\cmake.exe --build build/cli'
```
*(Note: first attempt used backslash-escaped inner quotes `\"...\"` inside `cmd.exe /c`, which PowerShell 5.1 passed literally as `'\' is not recognized...` exit `1`; wrapping the `cmd.exe /c` argument in single quotes with `call` succeeded.)*

Output (exit `0`):
```text
-- Building for: NMake Makefiles
-- The C compiler identification is MSVC 19.44.35230.0
-- Detecting C compiler ABI info
-- Detecting C compiler ABI info - done
-- Check for working C compiler: F:/BuildTools/VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64/cl.exe - skipped
-- Detecting C compile features
-- Detecting C compile features - done
-- Configuring done (2.7s)
-- Generating done (0.0s)
-- Build files have been written to: C:/Users/TenPa/AppData/Local/Temp/pandaco-lane3-work/build/cli
[ 10%] Building C object CMakeFiles/pandaco.dir/src/pandaco.c.obj
pandaco.c
[ 20%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzmaEnc.c.obj
LzmaEnc.c
[ 30%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzmaDec.c.obj
LzmaDec.c
[ 40%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzFind.c.obj
LzFind.c
[ 50%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzFindMt.c.obj
LzFindMt.c
[ 60%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzFindOpt.c.obj
LzFindOpt.c
[ 70%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/Alloc.c.obj
Alloc.c
[ 80%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/CpuArch.c.obj
CpuArch.c
[ 90%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/Threads.c.obj
Threads.c
[100%] Linking C executable pandaco.exe
[100%] Built target pandaco
EXIT:0
```

---

## 1. Invocation from `PATH`

Copied `pandaco.exe` to `%TEMP%\pandaco-lane3-bin\pandaco.exe` and prepended that directory to `$env:PATH`.

```text
=== 1. FROM PATH ===
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-bin\pandaco.exe
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-bin\pandaco.exe
pandaco 0.0.4-alpha
EXIT:0
pandaco - PandaCo LZMA (libbamboozmr) 0.0.4-alpha

Usage: pandaco [options] [files...]
HELP_EXIT:0
```
*(In sandboxed PowerShell 5.1 runs, PowerShell emitted its standard benign preamble `Attempting to perform the InitializeDefaultDrives operation on the 'FileSystem' provider failed.` before script output; it did not affect `pandaco` or exit codes.)*

---

## 2. Paths with spaces

Target: `"Dir With Spaces\Panda Notes (2026).txt"` (65 bytes, UTF-8 no BOM).

```text
=== 2. PATHS WITH SPACES ===
ORIG_SHA256: D16C8692DB58B39561CCDD7502F1C44A99CAF620C83ACF03B3C8CB883E4C1808
COMPRESS_EXIT: 0
LZMA_EXISTS: True
TEST_EXIT: 0
DECOMPRESS_EXIT: 0
ROUNDTRIP_SHA256: D16C8692DB58B39561CCDD7502F1C44A99CAF620C83ACF03B3C8CB883E4C1808
SHA256_MATCH: True
```

**Assessment**: Clean pass. Spaces and parentheses in both directory and file names work without issue.

---

## 3. Files in another directory

Tested from `%TEMP%\pandaco-lane3-test\cwd`:
- Relative sibling: `..\sibling\data.bin` (4096 random bytes)
- Nested subdirectory: `nested\deep\item.txt`
- Absolute path: `C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-test\abs_target\abs.txt`

```text
=== 3. FILES IN ANOTHER DIRECTORY ===
SIB_COMPRESS_EXIT: 0
SIB_LZMA_NEXT_TO_FILE: True
SIB_LZMA_IN_CWD: False
SIB_DECOMPRESS_EXIT: 0
SIB_SHA256_MATCH: True
NEST_COMPRESS_EXIT: 0
NEST_LZMA_NEXT_TO_FILE: True
NEST_LZMA_IN_CWD: False
NEST_DECOMPRESS_EXIT: 0
NEST_SHA256_MATCH: True
ABS_COMPRESS_EXIT: 0
ABS_LZMA_NEXT_TO_FILE: True
ABS_LZMA_IN_CWD: False
ABS_DECOMPRESS_EXIT: 0
ABS_SHA256_MATCH: True
```

**Assessment**: Clean pass. Output `.lzma` and decompressed files are always written adjacent to the input path, never dumped into CWD.

---

## 4. `-d` on a file without `.lzma` suffix

Copied the valid `.lzma` archive to `payload.dat` and `payload.LZMA`, then tested both plus the hinted `-c` workaround under PowerShell `>` vs `cmd.exe /c`.

```text
=== 4. -d WITHOUT .lzma SUFFIX ===
NO_SUFFIX_EXIT: 1
NO_SUFFIX_OUTPUT: pandaco: payload.dat: unknown suffix (expected .lzma); use -c
UPPER_SUFFIX_EXIT: 1
UPPER_SUFFIX_OUTPUT: pandaco: payload.LZMA: unknown suffix (expected .lzma); use -c
PS_REDIR_EXIT: 0
PS_REDIR_LEN: 132 (orig: 65)
PS_REDIR_FIRST16: FF FE 42 00 61 00 6D 00 62 00 6F 00 6F 00 20 00
PS_REDIR_HASH_MATCH: False
CMD_REDIR_EXIT: 0
CMD_REDIR_LEN: 65
CMD_REDIR_FIRST16: 42 61 6D 62 6F 6F 20 6E 6F 74 65 73 20 66 6F 72
CMD_REDIR_HASH_MATCH: True
```

**Assessment**:
- The refusal message `pandaco: payload.dat: unknown suffix (expected .lzma); use -c` (exit `1`) is clear and concise.
- **Minor Windows surprise**: `payload.LZMA` is also rejected because `src/pandaco.c` line 394 checks `strcmp(name + len - 5, ".lzma") == 0` (case-sensitive). On Windows, users sometimes encounter uppercase extensions.
- **Important PowerShell 5.1 trap**: A user who follows `; use -c` with `pandaco -d -c payload.dat > out.txt` in PowerShell 5.1 silently gets a **corrupted UTF-16LE file with BOM** (`FF FE 42 00 61 00 ...`, 132 bytes instead of 65), even though exit code is `0`. The exact same command under `cmd.exe /c` produces the exact 65-byte output (`42 61 6D 62 6F 6F ...`) with matching SHA-256. Consider mentioning in Windows docs that `-c` output should be redirected from `cmd.exe` (or via a file/binary stream in PowerShell 5.1) — not PowerShell 5.1's `>`.

---

## 5. `--json` into a pipe

### 5a–5e: Piped in PowerShell 5.1 (no `--no-banner`)
```text
=== 5. --json INTO A PIPE ===
-- 5a: compress --json (no --no-banner) raw line --
EXIT: 0
RAW: {"file":"Dir With Spaces\\json_sample.txt","mode":"compress","preset":6,"in":34,"out":53}
PARSED: file=Dir With Spaces\json_sample.txt mode=compress preset=6 in=34 out=53
-- 5b: -t --json raw line --
EXIT: 0
RAW: {"file":"Dir With Spaces\\json_sample.txt.lzma","mode":"test","in":53,"out":34}
PARSED: file=Dir With Spaces\json_sample.txt.lzma mode=test in=53 out=34
-- 5c: -d --json (overwrite with -f) raw line --
EXIT: 0
RAW: {"file":"Dir With Spaces\\json_sample.txt.lzma","mode":"decompress","in":53,"out":34}
PARSED: file=Dir With Spaces\json_sample.txt.lzma mode=decompress in=53 out=34
-- 5d: -c --json (JSON should route to stderr, data to stdout) --
EXIT: 0
STDERR_RAW: pandaco : {"file":"Dir With Spaces\\json_sample.txt","mode":"compress","preset":6,"in":34,"out":53}
At line:32 char:12
+ $jStdout = pandaco -c --json $jFile 2> j_stderr.txt
+            ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: ({"file":"Dir Wi...n":34,"out":53}:String) [], RemoteException
    + FullyQualifiedErrorId : NativeCommandError
ConvertFrom-Json : Invalid JSON primitive: pandaco.
At line:36 char:33
+ $jStderrObj = $jStderrContent | ConvertFrom-Json
+                                 ~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: (:) [ConvertFrom-Json], ArgumentException
    + FullyQualifiedErrorId : System.ArgumentException,Microsoft.PowerShell.Commands.ConvertFromJsonCommand

STDERR_PARSED: file= mode= preset= in= out=
-- 5e: absolute Windows path with backslashes in --json --
EXIT: 0
RAW: {"file":"C:\\Users\\TenPa\\AppData\\Local\\Temp\\pandaco-lane3-test\\abs_target\\abs.txt.lzma","mode":"test","in":40,"out":22}
PARSED_FILE: C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-test\abs_target\abs.txt.lzma
CONTAINS_DOUBLE_BACKSLASH_RAW: True
```

### 5d control (`cmd.exe` raw stderr capture)
```text
=== 5d (cmd.exe control): -c --json stderr ===
EXIT: 0
STDERR_RAW: {"file":"Dir With Spaces\\json_sample.txt","mode":"compress","preset":6,"in":34,"out":53}
STDERR_PARSED: file=Dir With Spaces\json_sample.txt mode=compress preset=6 in=34 out=53
DATA_STDOUT_LEN: 53
DATA_TEST_EXIT: 0 OUTPUT:
```

### 5f: Real TTY (ConPTY) `--json` without pipe or `--no-banner`
```text
=== 5f. REAL TTY (ConPTY) --json WITHOUT PIPE OR --no-banner ===
EXIT: 0
RAW_BYTES_LEN: 95114
STRIPPED_LINE_COUNT: 77
LAST_5_LINES:
  [▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀]
  [▀▀▀▀▀▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀▀▀▀▀▀▀▀]
  [▀▀▀▄▄▄▄▄▀▀▀]
  [{"file":"noclobber.txt","mode":"compress","preset":6,"in":17,"out":35}]
  []
```

**Assessment**:
- `pandaco.exe`'s JSON emission, backslash escaping (`\\`), and `-c --json` stderr routing are all correct and valid JSON.
- Banner auto-suppression works when piped because `PC_ISATTY(stdout)` is `0` (`src/pandaco.c` line 369). It does **not** check `!json`, so running `pandaco --json file` interactively in a TTY prints the 76-line banner above the JSON line unless `--no-banner` is supplied.
- In PowerShell 5.1, `2> file` converts native stderr lines into `ErrorRecord` text (`pandaco : ...` + `CategoryInfo` + `FullyQualifiedErrorId`), so callers cannot pipe `2> file` straight into `ConvertFrom-Json`. This is standard PowerShell 5.1 behavior.

---

## 6. `-` stdin/stdout in PowerShell 5.1

### 6a: Text pipe & `>` redirection (`"hello bamboo" | pandaco - > out.lzma`)
```text
=== 6. - STDIN/STDOUT IN POWERSHELL 5.1 ===
-- 6a: string pipe | pandaco - > out.lzma --
PIPE_COMPRESS_EXIT: 0
OUT_LZMA_LEN: 76
OUT_LZMA_FIRST16: FF FE 5D 00 00 00 00 00 FD FF 00 00 FD FF FD FF
TEST_OUT_LZMA_EXIT: 1
TEST_OUT_LZMA_OUTPUT: pandaco: out.lzma: data error
GET_CONTENT_DECOMPRESS_EXIT: 1
GET_CONTENT_DECOMPRESS_OUTPUT: pandaco: -: data error
```
Full hex dump of corrupted `out.lzma` (76 bytes):
```text
0000: FF FE 5D 00 00 00 00 00 FD FF 00 00 FD FF FD FF
0010: FD FF FD FF FD FF FD FF FD FF FD FF 00 00 34 00
0020: 19 00 49 00 FD FF FD FF 11 00 FD FF 50 05 39 00
0030: 09 00 FD FF 2D 00 2E 00 46 00 47 00 FD FF FD FF
0040: FD FF 4B 00 FD FF 00 00 0D 00 0A 00
```
Notice `FF FE` (UTF-16LE BOM) at offset `0x0000`, `5D 00 00 00 00 00` (classic LZMA1 header bytes expanded to 16-bit code units), `FD FF` (UTF-16LE `U+FFFD` replacement character wherever PowerShell 5.1 decoded an invalid byte such as `0x80` and `0xFF` in the LZMA header/stream), and trailing `0D 00 0A 00` (UTF-16LE CRLF appended by `Out-File` / `>`).

### 6b: `Get-Content -Encoding Byte raw.bin | pandaco -`
Input `raw.bin` (18 bytes):
```text
RAW_BIN_LEN: 18 SHA256: CE1E9DC26EDA7E4E65199FC85671515821CEE5C1BE89B7456E29232AF6C84FCA
RAW_BIN_HEX: 00 01 02 0A 0D 1A 7F 80 FE FF 41 42 43 00 DE AD BE EF
```
Captured `pandaco -` output via `cmd.exe` so redirection itself did not re-corrupt the `.lzma` file:
```powershell
cmd.exe /c "powershell -NoProfile -Command ""Get-Content -Encoding Byte '$rawBinPath' | pandaco -"" > ps_byte_pipe.lzma"
cmd.exe /c "pandaco -d - < ps_byte_pipe.lzma > ps_byte_pipe_decoded.txt"
```
Result:
```text
BYTE_PIPE_COMPRESS_EXIT: 0
BYTE_PIPE_DECODE_EXIT: 0
DECODED_LEN: 76 (expected 18)
DECODED_TEXT_ESCAPED: 0<CR><LF>1<CR><LF>2<CR><LF>10<CR><LF>13<CR><LF>26<CR><LF>127<CR><LF>128<CR><LF>254<CR><LF>255<CR><LF>65<CR><LF>66<CR><LF>67<CR><LF>0<CR><LF>222<CR><LF>173<CR><LF>190<CR><LF>239<CR><LF>
```
PowerShell 5.1 unrolled the `byte[]` into 18 separate objects and formatted each byte as a decimal text line (`0\r\n`, `1\r\n`, ..., `239\r\n` — 76 bytes total). `pandaco -` faithfully compressed those 76 ASCII bytes, not the 18 raw bytes of `raw.bin`.

### 6c: `cmd.exe` control check (real OS handle redirection)
```text
-- 6c: cmd.exe control check (real OS handle redirection) --
CMD_ENC_EXIT: 0
RAW_LZMA_LEN: 43
RAW_LZMA_FIRST16: 5D 00 00 80 00 FF FF FF FF FF FF FF FF 00 00 00
CMD_TEST_EXIT: 0 OUTPUT:
CMD_DEC_EXIT: 0
ROUNDTRIP_BIN_SHA256: CE1E9DC26EDA7E4E65199FC85671515821CEE5C1BE89B7456E29232AF6C84FCA
ROUNDTRIP_MATCH: True
```
Full hex dump of valid `raw.lzma` (43 bytes):
```text
0000: 5D 00 00 80 00 FF FF FF FF FF FF FF FF 00 00 00
0010: 52 51 07 8F B1 D4 D4 91 F5 CF A1 8F FF 6F 83 5C
0020: 94 40 80 36 8D FF FF 84 48 00 00
```
**Assessment**: `pandaco.exe`'s own `_setmode(..., _O_BINARY)` stdin/stdout handling is 100% correct and byte-exact under real OS handle redirection (`cmd.exe`). The failures in 6a and 6b are inherent to Windows PowerShell 5.1's text/object pipeline and `>` (`Out-File`) redirection. Users on Windows PowerShell 5.1 **must** be told not to pipe raw binary data or redirect binary stdout with `>` (use file arguments or `cmd.exe /c`).

---

## 7. No-clobber refusal on existing output

### 7a: Non-TTY (redirected stdout / stderr)

Via PowerShell 5.1 (`2>&1`):
```text
=== 7a. NO-CLOBBER REFUSAL (NON-TTY / REDIRECTED STDOUT) ===
SEED_COMPRESS_EXIT: 0
NC_COMPRESS_EXIT: 1
NC_COMPRESS_STDERR_AND_STDOUT:
pandaco : pandaco: C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-test\cwd\noclobber.txt.lzma: already exists (use
--force to overwrite)
At line:99 char:11
+ $ncOut1 = pandaco $ncFile 2>&1 | Out-String
+           ~~~~~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: (pandaco: C:\Use...e to overwrite):String) [], RemoteException
    + FullyQualifiedErrorId : NativeCommandError


NC_DECOMPRESS_EXIT: 1
NC_DECOMPRESS_STDERR_AND_STDOUT:
pandaco : pandaco: C:\Users\TenPa\AppData\Local\Temp\pandaco-lane3-test\cwd\noclobber.txt: already exists (use --force
to overwrite)
At line:103 char:11
+ $ncOut2 = pandaco -d "$ncFile.lzma" 2>&1 | Out-String
+           ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: (pandaco: C:\Use...e to overwrite):String) [], RemoteException
    + FullyQualifiedErrorId : NativeCommandError
```

Raw stderr via `cmd.exe` (no PowerShell `ErrorRecord` wrapping):
```text
=== 7a (cmd.exe raw stderr, non-TTY) ===
NC_COMPRESS_EXIT: 1
NC_COMPRESS_STDOUT_LEN: 0
NC_COMPRESS_STDERR: pandaco: noclobber.txt.lzma: already exists (use --force to overwrite)
NC_DECOMPRESS_EXIT: 1
NC_DECOMPRESS_STDOUT_LEN: 0
NC_DECOMPRESS_STDERR: pandaco: noclobber.txt: already exists (use --force to overwrite)
```

### 7b: Interactive real TTY (Win32 ConPTY, 160×100)

`src/logo_ascii.h` contains 76 `\n`-terminated banner lines. Running `pandaco noclobber.txt` and `pandaco -d noclobber.txt.lzma` inside a real pseudo-console (`CreatePseudoConsole`, where `_isatty(stdout) == 1`):

```text
=== 7b. REAL TTY (ConPTY) NO-CLOBBER: COMPRESS ===
EXIT: 1
RAW_BYTES_LEN: 95114
STRIPPED_LINE_COUNT: 77
NONEMPTY_LINES: 76
LAST_5_LINES:
  [▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀]
  [▀▀▀▀▀▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀▀▀▀▀▀▀▀]
  [▀▀▀▄▄▄▄▄▀▀▀]
  [pandaco: noclobber.txt.lzma: already exists (use --force to overwrite)]
  []

=== 7b. REAL TTY (ConPTY) NO-CLOBBER: DECOMPRESS ===
EXIT: 1
RAW_BYTES_LEN: 95109
STRIPPED_LINE_COUNT: 77
LAST_5_LINES:
  [▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀]
  [▀▀▀▀▀▀▀▀▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▄▀▀▀▀▀▀▀▀▀]
  [▀▀▀▄▄▄▄▄▀▀▀]
  [pandaco: noclobber.txt: already exists (use --force to overwrite)]
  []
```

**Candid assessment of refusal clarity**:
- The refusal text itself (`pandaco: <target>: already exists (use --force to overwrite)`) is **clear, accurate, and actionable**: it names the exact output path that blocked the operation, states why it refused, and names the exact flag (`--force`) to override. Exit code `1` and zero-byte stdout on non-TTY are right.
- **UX friction in a real TTY**: Because `pandaco_print_logo(stdout)` runs unconditionally on line 369 *before* input validation or the no-clobber check on line 403, a human running `pandaco existing.txt` in a normal 30–50 row terminal gets blasted with **76 lines (~95 KB) of ANSI art** scrolling past, pushing their previous command history completely off-screen, just to display a 1-line refusal at the bottom. Same happens for `--json` on a TTY (5f) or a typo'd filename. Checking file existence / output collision (or deferring the banner until work succeeds, or keeping the banner for bare `pandaco` invocation only) would be worth considering in a future polish pass — **not changed here per brief**.

---

## Cleanup

Removed temporary directories:
- `%TEMP%\pandaco-lane3-work`
- `%TEMP%\pandaco-lane3-test`
- `%TEMP%\pandaco-lane3-bin`
