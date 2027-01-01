# Lane 2 Evidence — Banner streak fix + visual verification

Date: 2026-12-31  
Host: PandaDesk-V3 (Windows; primary display `\\.\DISPLAY1` `2560x1440` at 96 DPI / 100% scale; secondary display `\\.\DISPLAY5` `1920x1080`)  
Base commit: `e277134` (`0.0.4-alpha: hi-res banner, AceBot fault fixes, Windows UTF-8 console fix`)  
Working-tree fix verified: `src/logo_ascii.h` (SGR-reset `\x1b[0m\n` before every newline in `pandaco_print_logo`)

## Summary

- **Pass** in all three available native Windows terminal environments:
  1. Legacy PowerShell 5.1 (`conhost.exe powershell.exe`)
  2. Windows Terminal `1.25.3551.0` + PowerShell 5.1
  3. Windows Terminal `1.25.3551.0` + `cmd.exe`
- **PowerShell 7 (`pwsh.exe`)**: Not installed on PandaDesk-V3 (not installed per brief instructions; verbatim proof below).
- Zero horizontal colour streaks, intact UTF-8 half-block glyphs (`▄` / `▀`), accurate panda / blue-slime / rainbow-cube 256-colour rendering, zero line-wrapping, and active console codepage restored cleanly from `850` to `850` on exit in every tested shell.
- No source files, `vendor/`, `build/`, or git branches in `F:\PandaCo-LZMA` were modified.

## Verified `src/logo_ascii.h` diff

Command:
```powershell
git -C F:\PandaCo-LZMA diff src/logo_ascii.h
```

Verbatim output:
```diff
warning: in the working copy of 'src/logo_ascii.h', LF will be replaced by CRLF the next time Git touches it
diff --git a/src/logo_ascii.h b/src/logo_ascii.h
index 621b6fb..e472fe7 100644
--- a/src/logo_ascii.h
+++ b/src/logo_ascii.h
@@ -11,6 +11,7 @@
 #define PANDACO_LOGO_ASCII_H
 
 #include <stdio.h>
+#include <string.h>
 
 static const char PANDACO_LOGO_ASCII[] =
 "                           \033[38;5;243m\xE2\x96\x84\033[38;5;240m\xE2\x96\x84\033[38;5;59m\xE2\x96\x84\033[38;5;243m\xE2\x96\x84\033[38;5;245m\033[48;5;102m\xE2\x96\x84\033[38;5;247m\033[48;5;244m\xE2\x96\x84\033[48;5;243m\xE2\x96\x84\033[48;5;245m\xE2\x96\x84\033[38;5;246m\033[48;5;247m\xE2\x96\x84\033[38;5;244m\033[49m\xE2\x96\x84\033[38;5;243m\xE2\x96\x84\033[38;5;245m\xE2\x96\x84\033[0m                                                                                                               \033[0m\n"
@@ -92,7 +93,19 @@ static const char PANDACO_LOGO_ASCII[] =
 
 static inline void pandaco_print_logo(FILE *out)
 {
-    fputs(PANDACO_LOGO_ASCII, out);
+    /* Reset the SGR attributes before every newline: some terminals
+     * (Windows Terminal / conhost with background-colour-erase) fill
+     * the rest of the row with the last cell's background colour,
+     * which streaks the art sideways. */
+    const char *p = PANDACO_LOGO_ASCII;
+    while (*p) {
+        const char *nl = strchr(p, '\n');
+        if (!nl) { fputs(p, out); break; }
+        fwrite(p, 1, (size_t)(nl - p), out);
+        fputs("\x1b[0m\n", out);
+        p = nl + 1;
+    }
+    fputs("\x1b[0m", out);
 }
 
 #endif /* PANDACO_LOGO_ASCII_H */
```

## Isolated build (clean temp clone)

Commands:
```powershell
git clone --branch main "F:\PandaCo-LZMA" "$env:TEMP\pandaco-lane2-work"
Copy-Item -Force "F:\PandaCo-LZMA\src\logo_ascii.h" "$env:TEMP\pandaco-lane2-work\src\logo_ascii.h"
Set-Location "$env:TEMP\pandaco-lane2-work"
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\fetch-sdk.ps1
cmd.exe /c "call F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat && F:\cmake\bin\cmake.exe -S . -B build/cli -DCMAKE_BUILD_TYPE=Release && F:\cmake\bin\cmake.exe --build build/cli"
```

Verbatim `fetch-sdk.ps1` output (no `tar.exe` fallback error; succeeded directly):
```text
OK: SDK 26.07 + specification verified and extracted under vendor/
```

Verbatim MSVC build output (exit code `0`, zero warnings):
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
-- Build files have been written to: C:/Users/TenPa/AppData/Local/Temp/pandaco-lane2-work/build/cli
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
```

Built binary: `C:\Users\TenPa\AppData\Local\Temp\pandaco-lane2-work\build\cli\pandaco.exe` (`169472` bytes). Removed with `$env:TEMP\pandaco-lane2-work` after verification (`TEMP_EXISTS=False`).

## Proof that PowerShell 7 (`pwsh.exe`) is not installed on PandaDesk-V3

Commands:
```powershell
Get-Command pwsh -ErrorAction SilentlyContinue
Get-Command pwsh.exe -ErrorAction SilentlyContinue
Test-Path "$env:ProgramFiles\PowerShell"
Test-Path "${env:ProgramFiles(x86)}\PowerShell"
Get-Command wt.exe, conhost.exe, powershell.exe, cmd.exe -ErrorAction SilentlyContinue | Format-Table Name, Source, Version -AutoSize
Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WindowsApps" -Filter "pwsh*" -ErrorAction SilentlyContinue
Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\pwsh.exe" -ErrorAction SilentlyContinue
```

Verbatim output:
```text
False
False

Name           Source                                                    Version         
----           ------                                                    -------         
wt.exe         C:\Users\TenPa\AppData\Local\Microsoft\WindowsApps\wt.exe 0.0.0.0         
conhost.exe    C:\WINDOWS\system32\conhost.exe                           10.0.26100.10248
powershell.exe C:\WINDOWS\System32\WindowsPowerShell\v1.0\powershell.exe 10.0.26100.10068
cmd.exe        C:\WINDOWS\system32\cmd.exe                               10.0.26100.9818 
```
(`Get-Command pwsh`, `Get-Command pwsh.exe`, `WindowsApps\pwsh*`, and the `App Paths\pwsh.exe` registry lookup all returned empty; `Test-Path` for both `Program Files\PowerShell` directories returned `False`. Windows Terminal package version via `Get-AppxPackage *Terminal*`: `Microsoft.WindowsTerminal 1.25.3551.0`.)

## Interactive environment note (`TERM` / `LANG`)

Machine and User `TERM` and `LANG` are unset on PandaDesk-V3:
```text
Machine TERM=[]
User TERM=[]
Process TERM=[dumb]
Machine LANG=[]
User LANG=[]
```
Because the non-interactive tool runner sets `Process TERM=[dumb]`, each spawned interactive terminal removed `TERM` (`Remove-Item Env:TERM` / `set TERM=`) before launching `pandaco`, matching a normal native Windows launch where `getenv("TERM")` is `NULL`.

## Screenshots & verbatim `chcp` results

In each session, `$env:TEMP\pandaco-lane2-work\build\cli` was prepended to `PATH` so the command shown on screen is bare `pandaco`.

### 1. Legacy PowerShell 5.1 (`conhost.exe`)

- Launch: `conhost.exe powershell.exe -NoProfile -ExecutionPolicy Bypass -File <scratch>\run_conhost.ps1 -ExeDir ... -ScratchDir ...`
- Font / geometry: Win32 `SetCurrentConsoleFontEx` (`Consolas`, height `9` px, `font_ok=True`), buffer/window `170 x 104`, window positioned at `(20, 10)` (captured frame `682x968` at `27,10`).
- Recorded diagnostics:
  ```text
  hwnd=12849078
  font_ok=True
  term_present=False
  cols=170
  rows=104
  buf_cols=170
  buf_rows=104
  cp_before_out=850
  cp_before_in=850
  cp_after_out=850
  cp_after_in=850
  exit_code=0
  ```
- Verbatim `chcp` on screen before and after `pandaco`:
  ```text
  Active code page: 850
  Active code page: 850
  ```
- Visual check: Zero horizontal colour streaks, intact half-block glyphs, crisp panda / blue-slime / rainbow-cube colours, zero line-wrapping, `chcp` restored to `850`.

![Legacy PowerShell 5.1 conhost running bare pandaco](lane-2-ps51-conhost.png)

### 2. Windows Terminal (`wt.exe`) + PowerShell 5.1

- Launch: `wt.exe -w new --title PANDACO_LANE2_WT_PS51 --suppressApplicationTitle powershell.exe -NoProfile -ExecutionPolicy Bypass -File <scratch>\run_wt_ps51.ps1 ...`
- Geometry: Moved/resized HWND to `(10, 5)` `1880 x 1015`, focused, sent `Ctrl+-` 6 times before signalling the shell to `Clear-Host` and run `chcp`, bare `pandaco`, `chcp` (captured frame `1866x1008` at `17,5`).
- Recorded diagnostics:
  ```text
  term_present=False
  cols=366
  rows=105
  cp_before_out=850
  cp_before_in=850
  cp_after_out=850
  cp_after_in=850
  exit_code=0
  ```
- Verbatim `chcp` on screen before and after `pandaco`:
  ```text
  Active code page: 850
  Active code page: 850
  ```
- Visual check: Zero horizontal colour streaks, intact half-block glyphs, accurate colours, zero line-wrapping, `chcp` restored to `850`.

![Windows Terminal with PowerShell 5.1 running bare pandaco](lane-2-windows-terminal-ps51.png)

### 3. Windows Terminal (`wt.exe`) + `cmd.exe`

- Launch: `wt.exe -w new --title PANDACO_LANE2_WT_CMD --suppressApplicationTitle cmd.exe /c <scratch>\run_wt_cmd.cmd <ExeDir> <ScratchDir>`
- Geometry: Same `(10, 5)` `1880 x 1015` resize + `Ctrl+-` 6 times before running `chcp`, bare `pandaco`, `chcp` (captured frame `1866x1008` at `17,5`).
- Recorded `mode con` and `TERM` output:
  ```text
  Status for device CON:
  ----------------------
      Lines:          105
      Columns:        366
      Keyboard rate:  31
      Keyboard delay: 1
      Code page:      850

  TERM=[]
  ```
- Verbatim `chcp` on screen before and after `pandaco`:
  ```text
  Active code page: 850
  Active code page: 850
  ```
- Visual check: Zero horizontal colour streaks, intact half-block glyphs, accurate colours, zero line-wrapping, `chcp` restored to `850`.

![Windows Terminal with cmd.exe running bare pandaco](lane-2-windows-terminal-cmd.png)

## Read-only observations (no source edits made)

1. **Trailing-space row padding in `PANDACO_LOGO_ASCII` (`src/logo_ascii.h`)**:
   Every banner row is padded with trailing spaces up to the full banner width before `\033[0m\n`. Measured directly from the C string literals in `src/logo_ascii.h`: `LOGO_ROWS=75`, `LOGO_MIN_COLS=150`, `LOGO_MAX_COLS=150`, `TRAILING_SPACES_MIN=0`, `TRAILING_SPACES_MAX=111`. Because trailing spaces are emitted explicitly on every row (even rows where the art ends well before the right edge), terminals narrower than the row width (150 columns in the current file; brief cited 153) will wrap every single line, and default `120x30` consoles also scroll the top of the art off screen.
2. **Uncoloured help headings on native Windows (`src/cli_theme.h`)**:
   `pandaco_theme_detect()` checks:
   ```c
   t.colour = PANDACO_ISATTY(1) && !(no_color && *no_color) &&
              term && *term && strcmp(term, "dumb") != 0;
   ```
   On native Windows (`conhost.exe`, Windows Terminal + PowerShell 5.1, Windows Terminal + `cmd.exe`), `getenv("TERM")` is `NULL` by default. Even though `src/pandaco.c` enables `ENABLE_VIRTUAL_TERMINAL_PROCESSING` and the 256-colour banner renders in full colour, `t.colour` evaluates to `false`, leaving the `pandaco` and `Usage:` headings uncoloured plain text in all three screenshots. (Similarly, `t.utf8` checks `getenv("LANG")`, which is also `NULL` on native Windows.)
