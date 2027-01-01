# Lane 1 Evidence — Windows Wildcard Expansion (`src/pandaco.c`)

- **Branch:** `windows-hardening` (created from `main` at `e277134cf83787ba54d35049682dd4d153ff3902`)
- **Date:** 2026-12-31
- **Owned files modified/created:** `src/pandaco.c`, `docs/handoffs/evidence/lane-1-wildcards.md`
- **Commit status:** Uncommitted in working tree for verifier review (no commit to `main`, no push, no release).
- **Pre-existing dirty file (untouched):** `src/logo_ascii.h`

## 1. Branch & Base Verification

Command:
```powershell
git -C F:\PandaCo-LZMA rev-parse main; git -C F:\PandaCo-LZMA status -s; git -C F:\PandaCo-LZMA checkout -b windows-hardening
```

Verbatim output:
```text
e277134cf83787ba54d35049682dd4d153ff3902
 M src/logo_ascii.h
?? docs/handoffs/
Switched to a new branch 'windows-hardening'
```

## 2. LZMA SDK Fetch

Command:
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File F:\PandaCo-LZMA\scripts\fetch-sdk.ps1
```

Verbatim output (Windows `tar.exe` / bsdtar succeeded on `.7z` with exit code 0):
```text
OK: SDK 26.07 + specification verified and extracted under vendor/
```

## 3. Summary of Changes (`src/pandaco.c`)

`git -C F:\PandaCo-LZMA diff --stat src/pandaco.c`:
```text
 src/pandaco.c | 140 ++++++++++++++++++++++++++++++++++++++++++++++++++++++----
 1 file changed, 132 insertions(+), 8 deletions(-)
```

Changes made:
1. Replaced fixed `const char *files[256]` with a growable heap `FileList` (`items`, `len`, `cap`) with `filelist_free`, `filelist_push_owned`, and `filelist_push_copy` (using `malloc`/`memcpy` to avoid CRT deprecation warnings under strict MSVC `/std:c11`), with `size_t` overflow guards and cleanup before `main` returns.
2. Kept **Pass 1** option parsing allocation-free so early exits (`--help`, `--version`, `-h`, `-V`, unknown options, bare interactive TTY startup) never allocate heap memory.
3. Added **Pass 2** to collect positional arguments (respecting `--`) via `filelist_add_arg`:
   - Under `#ifdef _WIN32`:
     - Arguments without `*` or `?` are appended directly.
     - Arguments with `*` or `?` are expanded via `FindFirstFileA` / `FindNextFileA` / `FindClose`.
     - Preserves the argument's directory prefix up to and including the last `\`, `/`, or `:`.
     - Skips directories (`ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY`).
     - If `FindFirstFileA` returns `INVALID_HANDLE_VALUE` OR 0 non-directory files matched (e.g. `empty_dir\*` returning only `.` and `..`), passes the original argument through unchanged so `fopen` reports `pandaco: <arg>: cannot open` and never falls back to reading stdin.
     - Sorts matches produced by each wildcard argument via `qsort` (`strcmp`), without reordering separate user CLI arguments.
   - Under `#else` (POSIX): unchanged pass-through via `filelist_push_copy`.

## 4. MSVC Release Build & `/std:c11` Verification

Command (note: PowerShell 5.1 quote handling required single-quoting with `call` for `vcvars64.bat`):
```powershell
cmd.exe /c 'call "F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat" && F:\cmake\bin\cmake.exe -S F:\PandaCo-LZMA -B F:\PandaCo-LZMA\build\lane1 -DCMAKE_BUILD_TYPE=Release && F:\cmake\bin\cmake.exe --build F:\PandaCo-LZMA\build\lane1 --verbose'
```

Verbatim output (exit code 0, **zero warnings** on `src/pandaco.c` and all SDK sources):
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
-- Build files have been written to: F:/PandaCo-LZMA/build/lane1
Change Dir: 'F:/PandaCo-LZMA/build/lane1'

Run Build Command(s): F:/cmake/bin/cmake.exe -E env VERBOSE=1 nmake -f Makefile /nologo
	F:\cmake\bin\cmake.exe -SF:\PandaCo-LZMA -BF:\PandaCo-LZMA\build\lane1 --check-build-system CMakeFiles\Makefile.cmake 0
	F:\cmake\bin\cmake.exe -E cmake_progress_start F:\PandaCo-LZMA\build\lane1\CMakeFiles F:\PandaCo-LZMA\build\lane1\\CMakeFiles\progress.marks
	F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\nmake.exe  -f CMakeFiles\Makefile2 /nologo -L                  all
	F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\nmake.exe  -f CMakeFiles\pandaco.dir\build.make /nologo -L                  CMakeFiles\pandaco.dir\depend
	F:\cmake\bin\cmake.exe -E cmake_depends "NMake Makefiles" F:\PandaCo-LZMA F:\PandaCo-LZMA F:\PandaCo-LZMA\build\lane1 F:\PandaCo-LZMA\build\lane1 F:\PandaCo-LZMA\build\lane1\CMakeFiles\pandaco.dir\DependInfo.cmake "--color="
	F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\nmake.exe  -f CMakeFiles\pandaco.dir\build.make /nologo -L                  CMakeFiles\pandaco.dir\build
[ 10%] Building C object CMakeFiles/pandaco.dir/src/pandaco.c.obj
	F:\cmake\bin\cmake.exe -E cmake_cl_compile_depends --dep-file=CMakeFiles\pandaco.dir\src\pandaco.c.obj.d --working-dir=F:\PandaCo-LZMA\build\lane1 --filter-prefix="Note: including file: " -- F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\cl.exe @C:\Users\TenPa\AppData\Local\Temp\nmFD0A.tmp
pandaco.c
[ 20%] Building C object CMakeFiles/pandaco.dir/vendor/lzma-sdk-26.07/C/LzmaEnc.c.obj
...
[100%] Linking C executable pandaco.exe
	F:\cmake\bin\cmake.exe -E vs_link_exe --msvc-ver=1944 --intdir=CMakeFiles\pandaco.dir --rc="F:\WindowsKits\Windows Kits\10\bin\10.0.26100.0\x64\rc.exe" --mt="F:\WindowsKits\Windows Kits\10\bin\10.0.26100.0\x64\mt.exe" --manifests -- F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\link.exe /nologo @CMakeFiles\pandaco.dir\objects1.rsp @C:\Users\TenPa\AppData\Local\Temp\nm706.tmp
Visual Studio Non-Incremental Link
LINK:
F:\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\link.exe /nologo @CMakeFiles\pandaco.dir\objects1.rsp /out:pandaco.exe /implib:pandaco.lib /pdb:F:\PandaCo-LZMA\build\lane1\pandaco.pdb /version:0.0 /machine:x64 /INCREMENTAL:NO /subsystem:console kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib advapi32.lib /MANIFEST:EMBED,ID=1
[100%] Built target pandaco
```

Compiler flags (`F:\PandaCo-LZMA\build\lane1\CMakeFiles\pandaco.dir\flags.make`):
```text
# compile C with F:/BuildTools/VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64/cl.exe
C_DEFINES = 

C_INCLUDES = -IF:\PandaCo-LZMA\vendor\lzma-sdk-26.07\C -IF:\PandaCo-LZMA\src -IF:\PandaCo-LZMA\include

C_FLAGS = /DWIN32 /D_WINDOWS /O2 /Ob2 /DNDEBUG -std:c11 -MD
```

Note: `-std:c11` is active (MSVC accepts both `-std:c11` and `/std:c11`), and `src/pandaco.c` compiled cleanly with zero warnings even without `_CRT_SECURE_NO_WARNINGS`.

## 5. PowerShell 5.1 Verification (`$env:TEMP\pandaco-lane1-test`)

Test setup created files out of alphabetical order (`zeta.txt`, `alpha.txt`, `middle.txt`, `file2.txt`, `file1.txt`, `file10.txt`, `sub\c.txt`, `sub\a.txt`, `sub\b.txt`), a directory named `fake.txt`, and an empty directory `empty_dir`.

Verbatim output:
```text
=== ORIGINAL SHA-256 ===
alpha.txt FE19C7888DC261D42CF7A27925FF779562BA5C3C94121FDB505E013EF042F748
file1.txt D0A9917B14E0EE75086E8B8056096B8191C29E4D459F37D721500273B671C42C
file10.txt A7DF403E11BD42AD5DE68EAB739E9BFC16BA8E4488A12EB335642630DA767E8E
file2.txt A568C2CF1A0E5E3D3701F518CA70E5DBE10451EACAC141A4AC43E0141CE13AA0
middle.txt 7E609AF6B6355DA3862C6DAFA24FBAE7F83540129A89015F1C028B2D4D78F4B9
sub\a.txt A172A1D16B72CB9553DB4D131480BEA79315051FB492FD070470C0FBB394062E
sub\b.txt 2AEE852EDA122E4B06FC7BA7C4BDD86A9757227E176D9D17D0C70FE469135F4F
sub\c.txt 2C7DA5EBDA39778CA81AAB7479F8D3B33970E21A29B1A61F7B866BD6F71CC2A6
zeta.txt D6EB6914FEC6841F9FB4C2D4C0A208593D2DDE51C4CFCD973EAF29BDE33645B3

=== PS 5.1 TEST 1: *.txt sorted order (--json) + dir fake.txt skipped ===
{"file":"alpha.txt","mode":"compress","preset":6,"in":17,"out":36}
{"file":"file1.txt","mode":"compress","preset":6,"in":16,"out":34}
{"file":"file10.txt","mode":"compress","preset":6,"in":16,"out":33}
{"file":"file2.txt","mode":"compress","preset":6,"in":16,"out":34}
{"file":"middle.txt","mode":"compress","preset":6,"in":18,"out":36}
{"file":"zeta.txt","mode":"compress","preset":6,"in":16,"out":35}
EXIT=0

=== PS 5.1 TEST 2a: sub\*.txt prefix preservation ===
{"file":"sub\\a.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub\\b.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub\\c.txt","mode":"compress","preset":6,"in":5,"out":23}
EXIT=0

=== PS 5.1 TEST 2b: sub/*.txt forward-slash prefix preservation ===
{"file":"sub/a.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub/b.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub/c.txt","mode":"compress","preset":6,"in":5,"out":23}
EXIT=0

=== PS 5.1 TEST 3: ? wildcard (-t file?.txt.lzma) ===
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
EXIT=0

=== PS 5.1 TEST 4: empty_dir\* error pass-through (no stdin fallback) ===
pandaco: empty_dir\*: cannot open
EXIT=1

=== PS 5.1 TEST 5: *.nomatch error pass-through ===
pandaco: *.nomatch: cannot open
EXIT=1

=== PS 5.1 TEST 6a: -t *.lzma ===
{"file":"alpha.txt.lzma","mode":"test","in":36,"out":17}
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file10.txt.lzma","mode":"test","in":33,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
{"file":"middle.txt.lzma","mode":"test","in":36,"out":18}
{"file":"zeta.txt.lzma","mode":"test","in":35,"out":16}
EXIT=0

=== PS 5.1 TEST 6b: -d -f *.txt.lzma ===
{"file":"alpha.txt.lzma","mode":"decompress","in":36,"out":17}
{"file":"file1.txt.lzma","mode":"decompress","in":34,"out":16}
{"file":"file10.txt.lzma","mode":"decompress","in":33,"out":16}
{"file":"file2.txt.lzma","mode":"decompress","in":34,"out":16}
{"file":"middle.txt.lzma","mode":"decompress","in":36,"out":18}
{"file":"zeta.txt.lzma","mode":"decompress","in":35,"out":16}
EXIT=0

=== PS 5.1 TEST 6c: -d -f sub\*.txt.lzma ===
{"file":"sub\\a.txt.lzma","mode":"decompress","in":23,"out":5}
{"file":"sub\\b.txt.lzma","mode":"decompress","in":23,"out":5}
{"file":"sub\\c.txt.lzma","mode":"decompress","in":23,"out":5}
EXIT=0

=== POST-ROUNDTRIP SHA-256 ===
alpha.txt FE19C7888DC261D42CF7A27925FF779562BA5C3C94121FDB505E013EF042F748
file1.txt D0A9917B14E0EE75086E8B8056096B8191C29E4D459F37D721500273B671C42C
file10.txt A7DF403E11BD42AD5DE68EAB739E9BFC16BA8E4488A12EB335642630DA767E8E
file2.txt A568C2CF1A0E5E3D3701F518CA70E5DBE10451EACAC141A4AC43E0141CE13AA0
middle.txt 7E609AF6B6355DA3862C6DAFA24FBAE7F83540129A89015F1C028B2D4D78F4B9
sub\a.txt A172A1D16B72CB9553DB4D131480BEA79315051FB492FD070470C0FBB394062E
sub\b.txt 2AEE852EDA122E4B06FC7BA7C4BDD86A9757227E176D9D17D0C70FE469135F4F
sub\c.txt 2C7DA5EBDA39778CA81AAB7479F8D3B33970E21A29B1A61F7B866BD6F71CC2A6
zeta.txt D6EB6914FEC6841F9FB4C2D4C0A208593D2DDE51C4CFCD973EAF29BDE33645B3

=== PS 5.1 BONUS: >256 files (growable FileList) ===
COUNT=270 FIRST={"file":"many\\f001.dat","mode":"compress","preset":6,"in":9,"out":27} LAST={"file":"many\\f270.dat","mode":"compress","preset":6,"in":11,"out":30} EXIT=0

=== PS 5.1 BONUS: separate CLI arg order preserved ===
pandaco: zeta.txt: data error
pandaco: alpha.txt: data error
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
EXIT=1

=== PS 5.1 BONUS: -- separator with wildcard ===
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
EXIT=0
```

## 6. `cmd.exe` Verification (`%TEMP%\pandaco-lane1-test`)

Verbatim output:
```text
=== CMD TEST 1: *.txt sorted order + dir fake.txt skipped === 
{"file":"alpha.txt","mode":"compress","preset":6,"in":17,"out":36}
{"file":"file1.txt","mode":"compress","preset":6,"in":16,"out":34}
{"file":"file10.txt","mode":"compress","preset":6,"in":16,"out":33}
{"file":"file2.txt","mode":"compress","preset":6,"in":16,"out":34}
{"file":"middle.txt","mode":"compress","preset":6,"in":18,"out":36}
{"file":"zeta.txt","mode":"compress","preset":6,"in":16,"out":35}
EXIT=0 
 
=== CMD TEST 2a: sub\*.txt === 
{"file":"sub\\a.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub\\b.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub\\c.txt","mode":"compress","preset":6,"in":5,"out":23}
EXIT=0 
 
=== CMD TEST 2b: sub/*.txt === 
{"file":"sub/a.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub/b.txt","mode":"compress","preset":6,"in":5,"out":23}
{"file":"sub/c.txt","mode":"compress","preset":6,"in":5,"out":23}
EXIT=0 
 
=== CMD TEST 3: file?.txt.lzma === 
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
EXIT=0 
 
=== CMD TEST 4: empty_dir\* === 
pandaco: empty_dir\*: cannot open
EXIT=1
 
=== CMD TEST 5: *.nomatch === 
pandaco: *.nomatch: cannot open
EXIT=1
 
=== CMD TEST 6a: -t *.lzma === 
{"file":"alpha.txt.lzma","mode":"test","in":36,"out":17}
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file10.txt.lzma","mode":"test","in":33,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
{"file":"middle.txt.lzma","mode":"test","in":36,"out":18}
{"file":"zeta.txt.lzma","mode":"test","in":35,"out":16}
EXIT=0 
 
=== CMD TEST 6b: -d -f *.txt.lzma === 
{"file":"alpha.txt.lzma","mode":"decompress","in":36,"out":17}
{"file":"file1.txt.lzma","mode":"decompress","in":34,"out":16}
{"file":"file10.txt.lzma","mode":"decompress","in":33,"out":16}
{"file":"file2.txt.lzma","mode":"decompress","in":34,"out":16}
{"file":"middle.txt.lzma","mode":"decompress","in":36,"out":18}
{"file":"zeta.txt.lzma","mode":"decompress","in":35,"out":16}
EXIT=0 
 
=== CMD TEST 6c: -d -f sub\*.txt.lzma === 
{"file":"sub\\a.txt.lzma","mode":"decompress","in":23,"out":5}
{"file":"sub\\b.txt.lzma","mode":"decompress","in":23,"out":5}
{"file":"sub\\c.txt.lzma","mode":"decompress","in":23,"out":5}
EXIT=0 
 
=== CMD BONUS: separate CLI arg order preserved === 
{"file":"zeta.txt.lzma","mode":"test","in":35,"out":16}
{"file":"file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"file2.txt.lzma","mode":"test","in":34,"out":16}
{"file":"alpha.txt.lzma","mode":"test","in":36,"out":17}
EXIT=0 

=== CMD BONUS: drive-relative prefix === 
{"file":"C:file1.txt.lzma","mode":"test","in":34,"out":16}
{"file":"C:file2.txt.lzma","mode":"test","in":34,"out":16}
EXIT=0 

=== CMD BONUS: piped stdin ignored on empty_dir\* === 
pandaco: empty_dir\*: cannot open
EXIT=1

=== POST-CMD-ROUNDTRIP SHA-256 ===
alpha.txt FE19C7888DC261D42CF7A27925FF779562BA5C3C94121FDB505E013EF042F748
file1.txt D0A9917B14E0EE75086E8B8056096B8191C29E4D459F37D721500273B671C42C
file10.txt A7DF403E11BD42AD5DE68EAB739E9BFC16BA8E4488A12EB335642630DA767E8E
file2.txt A568C2CF1A0E5E3D3701F518CA70E5DBE10451EACAC141A4AC43E0141CE13AA0
middle.txt 7E609AF6B6355DA3862C6DAFA24FBAE7F83540129A89015F1C028B2D4D78F4B9
sub\a.txt A172A1D16B72CB9553DB4D131480BEA79315051FB492FD070470C0FBB394062E
sub\b.txt 2AEE852EDA122E4B06FC7BA7C4BDD86A9757227E176D9D17D0C70FE469135F4F
sub\c.txt 2C7DA5EBDA39778CA81AAB7479F8D3B33970E21A29B1A61F7B866BD6F71CC2A6
zeta.txt D6EB6914FEC6841F9FB4C2D4C0A208593D2DDE51C4CFCD973EAF29BDE33645B3
```

## 7. Cleanup & Working Tree Status

Both temporary directories removed and confirmed absent:
```text
TEMP_EXISTS=False
BUILD_EXISTS=False
```

`git -C F:\PandaCo-LZMA status -s`:
```text
 M src/logo_ascii.h
 M src/pandaco.c
?? docs/handoffs/
```
