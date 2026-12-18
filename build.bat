@echo off
rem Build sniplite: x86-64 assembly where speed matters (capture, composition, drawing,
rem the capture overlay, images: src\*.S, GNU as through gcc) and C for the rest
rem (src\*.c). No C runtime: src\crt.c has the few library functions the C uses.
rem Each program carries its texts in every language (src\lang.c, src\lang_text.h).
rem Needs MinGW-w64 binutils and gcc on PATH (e.g. w64devkit). Output goes to build\.
setlocal
cd /d "%~dp0"
where gcc >nul 2>nul || (echo gcc not found: put MinGW-w64 ^(e.g. w64devkit^) on PATH & exit /b 1)
if not exist build\portable mkdir build\portable || exit /b 1

rem src\start.S is the entry point (start); every program links only what it uses.
set CF=-Isrc -Ires -Ibuild -std=c11 -Os -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers ^
 -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -fno-math-errno -ffunction-sections -fno-data-sections -fno-ident ^
 -fno-unwind-tables -fno-asynchronous-unwind-tables -fmerge-all-constants
set LDFLAGS=-nostdlib -nostartfiles -e start -s -Wl,--gc-sections -Wl,--nxcompat -Wl,--dynamicbase ^
 -Wl,--high-entropy-va

rem Generate the optional language tables from the same editable text rows as the program.
gcc -Isrc -std=c11 -Os -Wall -Wextra -D_WIN32_WINNT=0x0A00 src\tools\pack_languages.c -lcabinet -o build\pack-lang.exe || exit /b 1
build\pack-lang.exe > build\lang_packed.h || exit /b 1

windres --input-format=rc -O coff -I res res\sniplite.rc build\sniplite.res || exit /b 1
windres --input-format=rc -O coff -I res -DSNIPLITE_CLI res\sniplite.rc build\cli.res || exit /b 1

set APP_SRC=src\start.S src\main.c src\cli.c src\process.c src\ov_base.S src\ov_edit.S ^
 src\ov_paint.S src\ov_show.S src\ov_input.S src\present.S src\shot.S src\draw.S src\pin.c src\image.S src\image_file.c ^
 src\config.c src\ini.c src\settings.c src\ripple.c src\util.c src\ipc.c src\lang.c src\crt.c ^
 src\ocr.c src\ocr_ui.c src\ocr_table.c src\ocr_get.c src\scroll.c src\snap.c src\gif.c src\gif_rec.c src\rec.c src\rec_av.c src\hdr.c src\wgc.c src\image_edit.c src\ov_style.c src\ov_rot.c
set APP_LIBS=%LDFLAGS% -lkernel32 -luser32 -lgdi32 -ldwmapi -limm32 -lshell32 -luuid -lgcc
gcc %CF% -fno-function-sections -Wl,--subsystem,windows -o build\sniplite.exe %APP_SRC% src\update.c src\uninstall.c build\sniplite.res %APP_LIBS% -lwinhttp -ladvapi32 || exit /b 1
gcc %CF% -fno-function-sections -DSNIPLITE_PORTABLE=1 -Wl,--subsystem,windows -o build\portable\sniplite.exe %APP_SRC% build\sniplite.res %APP_LIBS% || exit /b 1
gcc %CF% -DCONSOLE -Wl,--subsystem,console -o build\sniplite.com src\start.S src\console.c src\process.c ^
 src\crt.c build\cli.res %LDFLAGS% -lkernel32 -luser32 -lgcc || exit /b 1

rem Build the standard per-user NSIS uninstaller. Portable EXEs do not include it.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "%~dp0build-uninstaller.ps1" || exit /b 1
windres --input-format=rc -O coff -I res -I build res\setup.rc build\setup.res || exit /b 1
gcc %CF% -DSETUP -Wl,--subsystem,windows -o build\sniplite_win_setup_amd64.exe src\start.S src\setup.c ^
 src\util.c src\lang.c src\ini.c src\crt.c build\setup.res %LDFLAGS% -lkernel32 -luser32 -lgdi32 -lole32 -lshell32 -ladvapi32 -luuid -lgcc ^
 || exit /b 1

for %%f in (build\sniplite.exe build\portable\sniplite.exe build\sniplite.com build\sniplite_win_setup_amd64.exe) do echo %%f  %%~zf bytes
