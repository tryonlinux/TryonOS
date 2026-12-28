# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

TryonOS is a hobby x86-64 OS. It is a shell plus standalone programs that run one at a time as
UEFI applications. Freestanding C, plus some assembly. The host is macOS with Homebrew: llvm/lld,
qemu, nasm and python3.

## Commands

```sh
make                         # build everything into build/ (laid out like the USB stick)
make build/bin/games/gbc.efi # build one program
make -B build/bin/games/x.efi TEST=-DX_TEST   # build a program's #ifdef X_TEST setup; rebuild with -B, no TEST, after
make image IMG=build/test.img                 # update a disk image (made once, keeps /home)
make run                     # make image + boot build/usb.img in QEMU (OVMF/UEFI)
make run-bios                # same disk under SeaBIOS
make usb USB=/Volumes/NAME   # copy onto a real FAT32 stick
make fetch                   # interactive, pinned (tools/fetch.sha256) downloads of everything not in git
```

Tests run on the Mac, not in QEMU:

```sh
make keys-test               # keyboard parser (tests/keys_test.c)
make crypto-test             # diary crypto vs reference vectors / hashlib / OpenSSL
make exfat-test              # src/exfat.c vs images macOS writes; fsck_exfat on what it writes
make gbc-test                # Game Boy core vs test ROMs (needs make fetch → tests/gbc-roms)
build/gbc/gbc_test ROM [frames] [out.ppm]   # one ROM; stops on Passed/Failed
make host / make host-whisper                # chat / whisper as native Mac programs (tests/host.c)
python3 tests/keys_qemu.py   # headless QEMU keyboard tests on disposable images under build/
```

There is no linter. Compiler warnings (`-Wall -Wextra`) should stay clean.

## Architecture

- **Programs:** `src/bin/**/x.c` becomes `/bin/**/x.efi`. The Makefile picks them up by wildcard,
  so there is no list to edit. Folders: `bin/` holds file tools, plus `apps/`, `games/` and
  `system/`.
  - Each program links with `src/lib.c src/keys.c src/math.c src/gfx.c`, plus any `EXTRA_<dir/name>`
    sources set in the Makefile. For example, gbc gets `src/gbc/*.c`.
  - A program starts with `efi_main` → `prog_init(image, st)`. It declares `ABOUT("usage", "text")`,
    which the shell reads out of the .efi file for `help`.
  - Aliases (rm→del and so on) live in `find_program`/`real_name` in `src/lib.c`.
- **Docs:** every program needs `man/<name>.txt`, which is what `help <name>` shows. Also add it to
  README.md's program tables, and add third-party code to `man/credits.txt`.
- **Runtime (`src/lib.h`):** the only interface programs use. It covers console, files (UEFI
  SimpleFS on the boot stick, `vol`/`cwd`), `gfx_*` framebuffer, `sound_*`/`sound_stream`,
  `keys_*`/`key_held` and `time_us`. It also has multicore (`cores_start`/`parallel`) and
  `alloc_big`, `battery()` (a ThinkPad's EC, as its DSDT's _BST/_BIF read it) and `cpu_stats`
  (MPERF busy %, Intel's thermal MSRs). Nothing else has to talk to hardware.
- **Shell:** `src/os.c` and `src/con.c` (pixel console) build `EFI/BOOT/BOOTX64.EFI`. It runs
  programs with LoadImage/StartImage. While it waits for a command, a status bar (con.c's
  `con_bar`, filled by os.c's `status_bar` once a second) takes the top row. Its icons are
  con.c `shape()` glyphs at U+E010-E014 and U+E020-E028. It goes away while a program runs, and
  the text and pixels stay put on the screen.
- **Terminals:** `src/tasks.c` (in the shell) runs six terminals, each a tree of panes (tmux-style
  splits, up to `TERM_PANES` tasks). Each pane is a task with its own stack, shell, con.c screen
  (`con_vt`, placed in a part of `con_grid` with `con_vt_place`), keys, cwd and big-memory run
  id. A split terminal's status bar and pane titles are drawn with `con_strip`; a gfx program
  zooms its pane (`svc_gfx`). Switching is cooperative, through
  `TASK_SERVICE` (lib.h). lib.c hands over turns when a program waits for a key or sleeps. It
  also does when `due` is set (a 20 ms timer) and the program calls time_us, flush or a key
  read, at TPL_APPLICATION only. Drivers (voiced and so on) and the shell's own time_us never
  hand over, so services aren't re-entered. A loop that calls none of these is preempted:
  tasks.c's APIC timer handler (its own vector, or chained onto the firmware's APIC timer as
  in OVMF) redirects the interrupt's return into `pre_tramp` after 20 ms, only when RIP is in
  the pane's program image (lib.c registers it with `tsk->code`) and the task's `hold` is 0.
  lib.c holds it in file I/O (every exFAT handle goes through the TOP wrapper), alloc_big's
  shared list, `parallel` and direct keys. `ps` says whether preemption is on.
  Programs must not use UEFI's `Exit` (it fails unless they were started last): use
  `lib_setjmp`/`lib_longjmp` (diary) or return.
  - Crashes: tasks.c patches the IDT gates for #DE, #UD, #GP and #PF (`crash_start`, UEFI
    only). A fault whose RIP is in the current pane's program (or below 0x10000: a null
    function pointer, which the timer also catches since page 0 is often mapped) goes
    through `pre_tramp` to `crashed()`, which prints why and calls the program's `end(1)`
    (lib.c's `end_now`). Anything else chains to the firmware's handler.
  - Jobs (`man/jobs.txt`): a task with `term` -1 has no pane. `cmd &` starts one whose
    shell runs `once` and ends; Ctrl+Z (`stop_pane`) detaches the pane's task, stopped, and
    starts a new shell in its leaf; `fg` hands the caller's leaf to the job and parks the
    caller until the job ends or stops (`back`). os.c's `shell_loop` ends a shell when
    `job('e')` says so; terminal 1's first shell then calls `job('q')`.
  - Shared exFAT: the shell publishes its exFAT root (`files_share`, config table
    SHARED_FS); every program's lib_init opens its root through that, so one exFAT state
    serves all panes, each call at TPL_CALLBACK.
  - `/bin` programs start at lib.c's `lib_entry` (`APP_LDFLAGS`, `-DLIB_ENTRY`), which calls
    `efi_main`. `ps`/`kill` set a pane's kill flag; lib.c's `check_killed` (at key reads, waits
    and flush, never in time_us) longjmps back there, or calls `lib_kill_hook` (tcc's start.c:
    exit). A resized pane gets `K_RESIZE` as a key, only in programs that call `con_resizes(1)`
    (texty, tvim). keys.c lets Alt+F1..F6 through to `tasks()->show` and pauses a hidden game.
  - Services (voiced, micd, whisperd, chatd, gpuchatd) list themselves with `service_add`
    (state, stop, memory). Their stop closes the timer, removes the config table and frees
    the model, but the code stays loaded, so a caller still holding the table gets "not
    loaded". The `service` command, `ps` and `kill NAME` use the list.
- **Games:**
  - Include `src/bin/games/game.h`, which wraps `efi_main` so that `keys_end()` always gives the
    keyboard back to firmware. It also has the board/timing/high-score helpers.
  - `src/keys.c` reads PS/2 or USB directly for held keys and releases.
  - `mine` is one program in parts: `src/bin/games/mine.c` includes `src/mine/*.c` in order, and
    each part uses the ones above it. `python3 tests/mine_qemu.py` plays it in headless QEMU.
    A save is the struct `g` up to `block`, then the blocks packed in runs. Changing `g`, the
    world's size or a material's number means a new `SAVE_VERSION` and keeping older worlds
    loadable in `src/mine/saves.c`.
- **BIOS boot:** `src/bios/` holds the MBR, a loader, and `bridge.efi`. The bridge provides
  UEFI-style services from the drivers in `src/drivers/` (shapes in `driver.h`; see
  `src/drivers/README.md`). Size limits are enforced in the Makefile.
- **Profiles:**
  - `PROFILE=thinkpad` (usually set in the git-ignored `config.mk`) turns on `NVIDIA=1`,
    which builds `gpu` and `gpuchat` (llm.asm NASM kernels). It also turns on `HDA=1`
    (`-DHDA`: Intel HD Audio instead of the PC speaker). Changing HDA needs `make -B`.
  - The plain PC build has only PC-speaker sound, so gbc and streamed audio are silent there.
    `make run` gives QEMU an Intel HD Audio card (`QEMU_SOUND`), so an HDA=1 build plays
    through the Mac's speakers.
- **tcc:** `src/tcc/` is TinyCC (fetched into `third_party/tinycc`) built as a PE-targeting
  `.efi`. It has its own libc (`src/tcc/libc.c`), and lib is recompiled with
  `malloc→lib_malloc`. `say` and `voiced` link through those same `build/tcc/*.o` objects.
  `lua` and `awk` (unchanged sources in `third_party/`, from `make fetch`) are compiled by
  `build/tcc/cross` against that libc, the same way as a `tcc -o` program. So a missing libc
  function shows up there as an undefined symbol. Export new libc functions in `symbols.c` too.
- **Portable cores:** `src/gbc/` (Game Boy emulator), `src/crypto.c` and `src/exfat.c` are
  plain C with no lib.h dependency. That's what lets them build on the Mac for tests. Keep
  them that way.
- **exFAT sticks:** `make usb-format` makes a small FAT32 `BOOT` partition at 1 MB (room for
  the BIOS code) and an exFAT `TRYONOS` one. When the boot disk has an exFAT partition with
  `/bin`, it is `/` (`src/exfat.c`, read/write, included into lib.c, through Block I/O; the
  BIOS bridge offers Block I/O for its disk) and FAT32 is `/boot`. `vol` is lib.c's own FILE
  doing that; `/models` means `/data/models` when that exists. FAT32-only sticks (and QEMU's
  `build/usb.img`) work as before. `make exfat-test` checks writes with macOS's `fsck_exfat`.
- **mp3:** `src/mp3/mp3.c` wraps minimp3 (decode) and shine (encode), fetched into `third_party/`.
  Third-party C builds against `src/clib`'s few headers, with `src/clib/clib.c` (memory that keeps
  block sizes, for realloc; strlen ...). listen, whisper and rec get `-DMP3` only when both are
  fetched; view, paint and wiki get `-DPICTURES` when stb_image is (`src/image`, plus WebP
  with `-DWEBP` when simplewebp is).
- **Wikipedia:** `wiki` reads Kiwix `.zim` files (`src/wiki/zim.c`: directory, title listing,
  clusters) from `/data/wikipedia`. zstd's educational decoder (`src/wiki/zstd.c`, `-DZSTD`)
  calls exit() on bad data; that longjmps back into zim.c. Pictures go among the text through
  `con_cell`/`con_pixels`/`con_hold` (lib.h; con.c's CON_PIXELS table), so a shell built
  before that shows them as `[Picture n]` links. The test file is the Jesus article with its
  pictures: `python3 -I tools/zim_extract.py -web build/wiki/test-jesus.zim Jesus` (from
  en.wikipedia.org on the Mac; or from a big .zim: `tools/zim_extract.py BIG.zim out.zim Jesus`).
- **Spelling:** `src/spell.c` (EXTRA for tvim and diary) checks words against `/dict/words.txt`,
  which `tools/words.py` makes from SCOWL's en_US Hunspell files (`make fetch`) by expanding
  their affixes. The diary keeps its added words in the vault, never in `/home/.words`.
- **Dictation:** `src/dictate.c` (EXTRA for texty and tvim) takes speech from micd's MIC_SERVICE
  and words from whisperd's WHISPER_SERVICE, starting either if needed. `TEST=-DDICTATE_TEST`
  plays `/home/dictate.wav` as the mics, for QEMU.
- **Reading aloud:** `src/readaloud.c` (EXTRA for bible, texty and tvim) speaks pieces of
  text through voiced's VOICE_SERVICE (starting voiced if needed), making the next while one
  is heard; `heard` says which piece is playing, so the program can show it.
- **gbc:**
  - The core is cycle-stepped. Each CPU memory access calls `gb_cycle`, which steps the timer,
    PPU, APU and HDMA.
  - Save states are the raw `Gb` struct bytes between `version` and `state_end`. Changing those
    fields means bumping `STATE_VERSION`.
  - The frontend is `src/bin/games/gbc.c`. ROMs go in `/home/roms` on the stick.

## Rules for this repo

- **Disks:**
  - Never write to the Mac's internal drive as a target disk. `usb-bios DISK=` writes raw
    sectors, so check the device.
  - The user's QEMU window (`make run` on `build/usb.img`) may be in use by their kid, so don't
    kill or restart it. Test on a separate image (`IMG=build/test.img`, or similar) and run
    headless.
  - `make image` refuses while QEMU holds the image. Tell the user to close it and `make run`.
- **Content:**
  - Games must be original designs, not recreations of existing games.
  - Emulators run only the user's own ROMs, and none are bundled.
  - The OS has no networking, by design.
- **NVIDIA:** `nvidia/` (NVIDIA firmware) and `hw/` (hardware dumps) are git-ignored and
  private. They are for personal use only: never commit, distribute or modify them.
  `TODO.md`, `config.mk`, `build/`, `models/`, `third_party/` sources and test ROMs are
  ignored too.
- **Git:**
  - Commit and push only when asked.
  - The GitHub repo uses SHA-256 objects, so any fresh clone or `git init` must use
    `--object-format=sha256`.
- **Tool use:**
  - Keep Bash calls short and simple.
  - Edit sources with Edit rather than sed or python scripts.
  - Use `/bin/ls` and `/bin/cat`.
  - Run `rm` only with literal absolute paths.
