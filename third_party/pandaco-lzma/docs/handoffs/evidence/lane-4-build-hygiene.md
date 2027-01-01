# Lane 4 Evidence — Build Hygiene (Windows / MSVC)

- **Date:** 2026-12-31
- **Host:** PandaDesk-V3 (Windows PowerShell `5.1.26100.10248`)
- **Base commit audited:** `e277134` (`0.0.4-alpha: hi-res banner, AceBot fault fixes, Windows UTF-8 console fix`) on branch `main`
- **Isolated clones used (both deleted after verification):**
  - Baseline: `$env:TEMP\pandaco-lane4-clean`
  - Re-verification: `$env:TEMP\pandaco-lane4-verified`
- **Files modified in `F:\PandaCo-LZMA` (uncommitted working tree):**
  - `scripts/fetch-sdk.ps1`
  - `CMakeLists.txt`
  - `README.md`
- **Guardrails honored:** Did not touch `src/pandaco.c`, `src/logo_ascii.h`, `vendor/`, `build/`, or `.git` branches.

---

## 1. Host Toolchain Facts

```text
PSVersion: 5.1.26100.10248
7z.exe on PATH: <none>
ProgramFiles 7z: False
ProgramFiles(x86) 7z: False
tar.exe on PATH: C:\WINDOWS\system32\tar.exe
bsdtar 3.8.9 - libarchive 3.8.9 zlib/1.2.13.1-motley liblzma/5.8.3 bz2lib/1.0.8 libzstd/1.5.7 cng/2.0 libb2/bundled
cmake version:
cmake version 3.31.6
MSVC: F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\cl.exe
Microsoft (R) C/C++ Optimizing Compiler Version 19.44.35230 for x64
vswhere not found at C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe
AMD 7z.exe (off PATH): True (C:\Program Files\AMD\CIM\Bin64\7z.exe)
Docker 7zr.exe (off PATH): True (F:\Docker\Program\7zr.exe)
```

---

## 2. Step 1 — Unmodified Clean-Clone Audit (`pandaco-lane4-clean`)

### 2.1 `scripts\fetch-sdk.ps1` and `scripts\fetch-sdk.bat`

`tar.exe` (`bsdtar 3.8.9`) extracted both `.7z` archives cleanly on this host.

```text
=== CALLER CWD BEFORE fetch-sdk.ps1 (dot-sourced vs -File) ===
Before (-File): C:\Users\TenPa\AppData\Local\Temp
OK: SDK 26.07 + specification verified and extracted under vendor/
ExitCode: 0, ElapsedSec: 2.77
After (-File): C:\Users\TenPa\AppData\Local\Temp
=== TEST DIRECT INVOCATION CWD MUTATION ===
Before (direct .ps1): C:\Users\TenPa\AppData\Local\Temp
OK: SDK 26.07 + specification verified and extracted under vendor/
After (direct .ps1): C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean
Second run (already extracted) ElapsedSec: 0.09
=== TEST fetch-sdk.bat ===
OK: SDK 26.07 + specification verified and extracted under vendor/
fetch-sdk.bat EXITCODE: 0
```

Extracted sentinel verification:

```text
vendor/lzma-sdk-26.07/C/LzmaEnc.c: True
vendor/lzma-specification/examples/a.lzma: present
vendor/lzma-sdk-26.07 top-level: Asm, bin, C, CPP, CS, DOC, Java
```

### 2.2 Rough Edges Found in Unmodified `scripts/fetch-sdk.ps1`

1. **Creates `$Dest` before checking extractor or exit code (silent-skip bug):** `Extract-7z` ran `New-Item -ItemType Directory -Force $Dest` *before* locating `7z.exe`/`tar.exe` or running extraction, and never checked `$LASTEXITCODE`. If an extraction failed or was interrupted, an empty/partial `$Dest` remained and every subsequent run silently skipped it.

   Verbatim reproduction:
   ```text
   === TEST EMPTY-DEST SILENT-SKIP BUG (unmodified fetch-sdk.ps1) ===
   OK: SDK 26.07 + specification verified and extracted under vendor/
   ExitCode: 0
   C\LzmaEnc.c exists after silent skip: False
   ```

2. **Mutates caller's working directory on direct invocation:** `Set-Location (Join-Path $PSScriptRoot "..")` leaves direct callers (`& .\scripts\fetch-sdk.ps1`) in the repo root instead of their original directory (`C:\Users\TenPa\AppData\Local\Temp` -> `C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean`).
3. **PowerShell 5.1 progress bar overhead:** `Invoke-WebRequest` runs with the default `$ProgressPreference = 'Continue'`.
4. **Standard 7-Zip install folders not probed:** If `7z.exe` is installed in `$env:ProgramFiles\7-Zip\7z.exe` or `${env:ProgramFiles(x86)}\7-Zip\7z.exe` off `PATH`, the script fell straight back to `tar.exe`.
5. **No sentinel file verification after extraction:** Did not verify `C\LzmaEnc.c` or `examples\a.lzma` exist before declaring `OK`.

*(Note: `CMakeLists.txt` lines 6 and 15 still reference `scripts/fetch-sdk.sh` in comment/error text; left unchanged as minimal scope.)*

### 2.3 CMake Outside `vcvars64.bat` (Plain PowerShell / `cmd.exe`)

Running the README's exact CMake configure command outside an x64 Native Tools / `vcvars64.bat` prompt fails because `nmake.exe` and `cl.exe` are not on `PATH`:

```text
=== PLAIN CMD CMAKE (RAW STDERR) ===
-- Building for: NMake Makefiles
CMake Error at CMakeLists.txt:2 (project):
  Running

   'nmake' '-?'

  failed with:

   no such file or directory


CMake Error: CMAKE_C_COMPILER not set, after EnableLanguage
-- Configuring incomplete, errors occurred!
EXITCODE: 1
```

### 2.4 CMake Inside `F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat` (Baseline)

**Default `NMake Makefiles` Release build (`build/cli`, CMake 3.31 CMP0092 omits `/W3` so MSVC defaults to `/W1`):**

```text
-- Building for: NMake Makefiles
-- The C compiler identification is MSVC 19.44.35230.0
-- Detecting C compiler ABI info
-- Detecting C compiler ABI info - done
-- Check for working C compiler: F:/BuildTools/VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64/cl.exe - skipped
-- Detecting C compile features
-- Detecting C compile features - done
-- Configuring done (1.3s)
-- Generating done (0.0s)
-- Build files have been written to: C:/Users/TenPa/AppData/Local/Temp/pandaco-lane4-clean/build/cli
...
[ 10%] Building C object CMakeFiles/pandaco.dir/src/pandaco.c.obj
	... cl.exe @C:\Users\TenPa\AppData\Local\Temp\nm1332.tmp
pandaco.c
...
[100%] Built target pandaco
EXITCODE: 0
Output binary exists at build\cli\pandaco.exe: True
```

`build/cli/CMakeFiles/pandaco.dir/flags.make`:
```makefile
C_DEFINES =

C_INCLUDES = -IC:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\vendor\lzma-sdk-26.07\C -IC:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\src -IC:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\include

C_FLAGS = /DWIN32 /D_WINDOWS /O2 /Ob2 /DNDEBUG -std:c11 -MD
```

Note: CMake passes `-std:c11` (MSVC's strict C11 flag, accepted identically to `/std:c11`) and `CMAKE_C_EXTENSIONS OFF`.

**`CMAKE_C_FLAGS` default cache values (`build/cli/CMakeCache.txt`):**
```text
CMAKE_C_FLAGS:STRING=/DWIN32 /D_WINDOWS
CMAKE_C_FLAGS_RELEASE:STRING=/O2 /Ob2 /DNDEBUG
CMAKE_GENERATOR:INTERNAL=NMake Makefiles
```

**Explicit `/W3` Release build (`build/cli-w3`):**
```text
[ 10%] Building C object CMakeFiles/pandaco.dir/src/pandaco.c.obj
pandaco.c
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\src\pandaco.c(373): warning C4996: 'fopen': This function or variable may be unsafe. Consider using fopen_s instead. To disable deprecation, use _CRT_SECURE_NO_WARNINGS. See online help for details.
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\src\pandaco.c(403): warning C4996: 'fopen': This function or variable may be unsafe. Consider using fopen_s instead. To disable deprecation, use _CRT_SECURE_NO_WARNINGS. See online help for details.
[ 20%..90%] (all 8 LZMA SDK .c files: 0 warnings)
[100%] Built target pandaco
W3 EXITCODE: 0
```

**Explicit `/W4` Release build (`build/cli-w4`):**
```text
[ 10%] Building C object CMakeFiles/pandaco.dir/src/pandaco.c.obj
pandaco.c
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\src\pandaco.c(373): warning C4996: 'fopen': This function or variable may be unsafe. Consider using fopen_s instead. To disable deprecation, use _CRT_SECURE_NO_WARNINGS. See online help for details.
C:\Users\TenPa\AppData\Local\Temp\pandaco-lane4-clean\src\pandaco.c(403): warning C4996: 'fopen': This function or variable may be unsafe. Consider using fopen_s instead. To disable deprecation, use _CRT_SECURE_NO_WARNINGS. See online help for details.
[ 20%..90%] (all 8 LZMA SDK .c files: 0 warnings)
[100%] Built target pandaco
W4 EXITCODE: 0
```

*(Note: `src/cli_theme.h` calls `getenv()`, which did not trigger `C4996` in this build; the only MSVC warnings emitted under both `/W3` and `/W4` were the two `fopen` `C4996` warnings in `src/pandaco.c` lines 373 and 403.)*

**Visual Studio multi-config generator check:**
```text
=== TEST VISUAL STUDIO 17 2022 MULTI-CONFIG GENERATOR ===
CMake Error at CMakeLists.txt:2 (project):
  Generator

    Visual Studio 17 2022

  could not find any instance of Visual Studio.

-- Configuring incomplete, errors occurred!
VS EXITCODE: 1
```
BuildTools on this host lives at `F:\BuildTools` without `vswhere.exe` at the standard installer path, so CMake defaults to the single-config `NMake Makefiles` generator (`build\cli\pandaco.exe`). Users with a standard Visual Studio install get a multi-config generator where Release requires `--config Release` and outputs `build\cli\Release\pandaco.exe`.

---

## 3. Step 2 — Minimal Fixes & Clean-Clone Re-Verification (`pandaco-lane4-verified`)

### 3.1 Diff Summary

```diff
diff --git a/CMakeLists.txt b/CMakeLists.txt
index d850669..4ca873b 100644
--- a/CMakeLists.txt
+++ b/CMakeLists.txt
@@ -27,6 +27,9 @@ add_executable(pandaco
   ${SDK}/Threads.c
 )
 target_include_directories(pandaco PRIVATE ${SDK} src include)
+if(MSVC)
+  target_compile_definitions(pandaco PRIVATE _CRT_SECURE_NO_WARNINGS)
+endif()
 if(NOT WIN32)
   # strict C11 hides fileno() and friends in glibc without this
   target_compile_definitions(pandaco PRIVATE _POSIX_C_SOURCE=200809L)
diff --git a/README.md b/README.md
index df72968..0963f65 100644
--- a/README.md
+++ b/README.md
@@ -29,7 +29,13 @@ cmake --build build/cli       # produces build/cli/pandaco (pandaco.exe on Windo
 ```
 
 On Windows, run `scripts\fetch-sdk.ps1` (or `scripts\fetch-sdk.bat`)
-instead of the shell script, then the same CMake commands.
+instead of the shell script (it checks `7z.exe` on `PATH`, standard
+7-Zip install folders, and Windows `tar.exe`), then run the CMake
+commands from an **x64 Native Tools Command Prompt** (or after calling
+`vcvars64.bat` for MSVC). Single-config generators (`NMake Makefiles`,
+`Ninja`) produce `build\cli\pandaco.exe`; multi-config Visual Studio
+generators require `cmake --build build/cli --config Release` and
+produce `build\cli\Release\pandaco.exe`.
 
 Works on Linux (gcc/clang) and Windows (MSVC or MinGW via CMake).
 The CLI compresses/decompresses the classic .lzma format
diff --git a/scripts/fetch-sdk.ps1 b/scripts/fetch-sdk.ps1
index ae9ca33..65eb141 100644
--- a/scripts/fetch-sdk.ps1
+++ b/scripts/fetch-sdk.ps1
@@ -1,27 +1,64 @@
 # Fetch and verify the pinned LZMA SDK 26.07 + specification archive.
 # Windows counterpart of scripts/fetch-sdk.sh. Public domain SDK (Igor Pavlov).
 $ErrorActionPreference = "Stop"
-Set-Location (Join-Path $PSScriptRoot "..")
-New-Item -ItemType Directory -Force vendor/original | Out-Null
+$prevProgress = $ProgressPreference
+$ProgressPreference = "SilentlyContinue"
+Push-Location (Join-Path $PSScriptRoot "..")
+try {
+    New-Item -ItemType Directory -Force vendor/original | Out-Null
 
-function Fetch-Verified($Url, $File, $Sha) {
-    if (-not (Test-Path $File)) { Invoke-WebRequest -Uri $Url -OutFile $File }
-    $actual = (Get-FileHash $File -Algorithm SHA256).Hash.ToLower()
-    if ($actual -ne $Sha) { throw "SHA-256 mismatch for $File : $actual" }
+    function Fetch-Verified($Url, $File, $Sha) {
+        if (-not (Test-Path $File)) { Invoke-WebRequest -Uri $Url -OutFile $File }
+        $actual = (Get-FileHash $File -Algorithm SHA256).Hash.ToLower()
+        if ($actual -ne $Sha) { throw "SHA-256 mismatch for $File : $actual" }
+    }
+    function Find-7zExtractor() {
+        $seven = Get-Command 7z.exe -ErrorAction SilentlyContinue
+        if ($seven) { return @{ Kind = "7z"; Path = $seven.Source } }
+        foreach ($candidate in @(
+            "$env:ProgramFiles\7-Zip\7z.exe",
+            "${env:ProgramFiles(x86)}\7-Zip\7z.exe"
+        )) {
+            if ($candidate -and (Test-Path $candidate)) { return @{ Kind = "7z"; Path = $candidate } }
+        }
+        $tar = Get-Command tar.exe -ErrorAction SilentlyContinue
+        if ($tar) { return @{ Kind = "tar"; Path = $tar.Source } }  # Windows 10/11 bsdtar reads .7z
+        return $null
+    }
+    function Extract-7z($Archive, $Dest, $Sentinel) {
+        $sentinelPath = Join-Path $Dest $Sentinel
+        if (Test-Path $sentinelPath) { return }
+        $extractor = Find-7zExtractor
+        if (-not $extractor) {
+            throw "Need 7-Zip (7z.exe) or Windows tar.exe to extract $Archive - install 7-Zip first"
+        }
+        if (Test-Path $Dest) { Remove-Item -Recurse -Force $Dest }
+        New-Item -ItemType Directory -Force $Dest | Out-Null
+        try {
+            if ($extractor.Kind -eq "7z") {
+                & $extractor.Path x -y "-o$Dest" $Archive | Out-Null
+            } else {
+                & $extractor.Path -xf $Archive -C $Dest
+            }
+            if ($LASTEXITCODE -ne 0) {
+                throw "$($extractor.Path) exited with code $LASTEXITCODE while extracting $Archive"
+            }
+            if (-not (Test-Path $sentinelPath)) {
+                throw "Extraction of $Archive completed but expected file $sentinelPath was not found"
+            }
+        } catch {
+            if (Test-Path $Dest) { Remove-Item -Recurse -Force $Dest }
+            throw
+        }
+    }
+    Fetch-Verified "https://github.com/ip7z/7zip/releases/download/26.07/lzma2607.7z" `
+        "vendor/original/lzma2607.7z" "bdea43c68b8b9aabe38b7c7f4ceac5a837ff3bfffa0fa69cdf71f17e3334b609"
+    Extract-7z "vendor/original/lzma2607.7z" "vendor/lzma-sdk-26.07" "C\LzmaEnc.c"
+    Fetch-Verified "https://www.7-zip.org/a/lzma-specification.7z" `
+        "vendor/original/lzma-specification.7z" "4529aca392d6b9598f72086e7d136b1e05d2863bf7a757836d3fd4f49e623b58"
+    Extract-7z "vendor/original/lzma-specification.7z" "vendor/lzma-specification" "examples\a.lzma"
+    Write-Host "OK: SDK 26.07 + specification verified and extracted under vendor/"
+} finally {
+    Pop-Location
+    $ProgressPreference = $prevProgress
 }
```

All three modified files preserve `CRLF` line endings (`CRLF=True LFOnly=False`).

### 3.2 Hardened `scripts/fetch-sdk.ps1` Re-Verification

```text
=== CHECK 1: CLEAN FETCH + DIRECT INVOCATION CWD & ProgressPreference ===
Before: CWD=C:\Users\TenPa\AppData\Local\Temp ProgressPreference=Continue
OK: SDK 26.07 + specification verified and extracted under vendor/
After:  CWD=C:\Users\TenPa\AppData\Local\Temp ProgressPreference=Continue ElapsedSec=1.21
Sentinels: LzmaEnc.c=True a.lzma=True

=== CHECK 2: EMPTY-DEST SELF-HEAL ===
OK: SDK 26.07 + specification verified and extracted under vendor/
ExitCode: 0
C\LzmaEnc.c exists after self-heal: True

=== CHECK 3: CORRUPT-ARCHIVE FAILURE & PARTIAL DEST CLEANUP ===
tar.exe: Error opening archive: Unrecognized archive format
C:\WINDOWS\system32\tar.exe exited with code 1 while extracting vendor/original/corrupt-test.7z
Corrupt-archive ExitCode: 1
Partial bad-dest-test exists after failure: False

=== CHECK 4: fetch-sdk.bat ===
OK: SDK 26.07 + specification verified and extracted under vendor/
fetch-sdk.bat ExitCode: 0
```

### 3.3 Re-Verified Verbose MSVC Release Builds (Default, `/W3`, `/W4`)

All three configurations built cleanly with **0 errors and 0 warnings** across `src/pandaco.c` and all 8 LZMA SDK `.c` files:

- **Default (`build/cli`):**
  ```makefile
  C_DEFINES = -D_CRT_SECURE_NO_WARNINGS
  C_FLAGS = /DWIN32 /D_WINDOWS /O2 /Ob2 /DNDEBUG -std:c11 -MD
  ```
  Result: `[100%] Built target pandaco`, `DEFAULT EXITCODE: 0`, **0 errors, 0 warnings**.

- **`/W3` (`build/cli-w3`):**
  ```makefile
  C_DEFINES = -D_CRT_SECURE_NO_WARNINGS
  C_FLAGS = /W3 /O2 /Ob2 /DNDEBUG -std:c11 -MD
  ```
  Result: `[100%] Built target pandaco`, `W3 EXITCODE: 0`, **0 errors, 0 warnings** (was 2 `C4996` warnings).

- **`/W4` (`build/cli-w4`):**
  ```makefile
  C_DEFINES = -D_CRT_SECURE_NO_WARNINGS
  C_FLAGS = /W4 /O2 /Ob2 /DNDEBUG -std:c11 -MD
  ```
  Result: `[100%] Built target pandaco`, `W4 EXITCODE: 0`, **0 errors, 0 warnings** (was 2 `C4996` warnings).

---

## 4. Cleanup Verification

```text
clean removed: True
verified removed: True
```

Modified files in `F:\PandaCo-LZMA` (uncommitted): `CMakeLists.txt`, `README.md`, `scripts/fetch-sdk.ps1`.
Evidence file: `F:\PandaCo-LZMA\docs\handoffs\evidence\lane-4-build-hygiene.md`.
