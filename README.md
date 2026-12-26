<p align="center">
  <img src="docs/assets/tryonos.svg" alt="TryonOS — built from the metal up." width="760">
</p>

<p align="center">
  <strong>A little operating system with a shell, an arcade, a C compiler, and an AI that runs right on the machine.</strong>
</p>

<p align="center">
  x86-64 · UEFI + legacy BIOS bridge · C + assembly · Local AI · MIT
</p>

<p align="center">
  <a href="#take-it-for-a-spin">Get started</a> ·
  <a href="#the-programs">Every program</a> ·
  <a href="#the-llmasm-connection">The llm.asm connection</a> ·
  <a href="#under-the-hood">Under the hood</a>
</p>

Boot a USB stick. Get a prompt. Write some C, run an old BASIC program, play some Space Capital,
or ask a local model to help make something new.

**TryonOS is a hobby operating system for the joy of having a whole computer to play with.**
It boots directly into its own environment, uses firmware services to get things done,
and adds its own hardware support where the interesting problems begin. The shell,
applications, games, graphics, and CPU inference code are mostly C, with assembly for
booting and the low-level pieces.

> **Disclaimer:** TryonOS is an experimental hobby project, provided as is, with no warranty
> (see the [MIT licence](LICENSE)). It runs with full control of the machine: there is no
> memory protection between programs, and its own drivers program sound, audio DSP and NVIDIA
> GPU hardware directly, using vendor firmware those companies did not write for it. Some
> build steps write straight to a disk (`make usb-format`, `make usb-bios`), so check the
> device name before running them. Use it on hardware you can afford to experiment with, and
> keep backups of anything you care about. TryonOS is not affiliated with or endorsed by
> Lenovo, NVIDIA, Intel, Alibaba (Qwen), OpenAI (Whisper), Kyutai, Kiwix or Wikipedia.

## A computer you can make things on

- **A real prompt.** Files and directories, command history, Tab completion, pipes,
  redirection, and a built-in manual. Your work lives in `/home` on the boot drive. A status bar
  shows CPU, memory, the time, what's running in the background, the volume and the battery.
- **Programming on the machine itself.** Edit with `texty` (F5 runs C, BASIC or Lua), or with
  `tvim`, a vi-style editor with modes, operators, registers, macros, `:s` and spell checking.
  TinyCC can run C immediately or produce a standalone `.efi` program.
- **An arcade in the box.** Seventeen games, from text-mode snake and falling blocks to
  pixel pinball, a marble-chain shooter, gem swapping, a penguin platformer, a wireframe tank battle, and
  SpaceCap, a space trading game with real-time dogfights, plus `gbc`, a Game Boy and Game
  Boy Color emulator for your own cartridges.
- **Local AI.** `chat` runs supported Qwen2/Qwen3 GGUF models on the CPU. `gpuchat` adds
  an experimental NVIDIA Ampere path (Qwen3-4B unless you name another). The chat tools can work with files, shell commands,
  C, and BASIC, with prompts before commands and file writes.
- **Speech, offline.** `whisper` turns recordings into text; `say` speaks with a neural
  voice, and the chat programs read their replies aloud a sentence at a time, as they're
  written. On the ThinkPad build, `rec` records from the laptop's built-in microphones, and
  texty and tvim take dictation.
- **A voice assistant.** Say "hey paddy" at the shell prompt, then ask something: `whisper`
  writes down what you said, the AI (Qwen3-4B kept ready on the GPU, or `chat` on the CPU)
  answers, and `say` speaks the answer as it's written. Everything stays on the machine.
  ThinkPad build; turn it on with `wake` or in `config`.
- **Settings in one place.** `config` has menus for what starts with TryonOS, hey paddy,
  sound, and the screen, plus a live view of what's loaded.
- **Small everyday tools.** A calculator (scientific, programmer, graphing, dates, units), a
  picture viewer, a keyboard paint program, an encrypted diary with spell checking, calendar,
  Bible reader, offline Wikipedia with its pictures, music player (MP3 and WAV), text editor,
  and the file utilities a little OS should have.
- **Room for old machines.** UEFI on x86-64 PCs, plus a BIOS bridge for legacy boot.
  Games can read PS/2 and USB boot keyboards directly for held keys and releases, and mice
  the same way.

## The programs

### Make things, read things, talk to the machine

| Program | What it does |
| --- | --- |
| [`texty`](man/texty.txt) | Full-screen text editor. F5 saves and runs C, BASIC or Lua files; Ctrl+D takes dictation (ThinkPad build: the built-in mics and whisper); Ctrl+R reads it aloud with the `say` voice. |
| [`tvim`](man/tvim.txt) | A vi-style editor, written from scratch, that looks like LazyVim (tokyonight colours, lualine, which-key on Space, word completion, a start screen): normal, insert and visual (char, line, block) modes, counts, operators and text objects, undo, `.`, registers, macros, search and `:s`, `gcc` comments; `:run` runs the file; F4 takes dictation; F6 (`:say`) reads it aloud; spell checking (`:set spell`, `]s`, `z=`, `:spellcheck`). |
| [`tcc`](man/tcc.txt) | TinyCC on TryonOS: compile and run C, or save a standalone EFI program. Optional download. |
| [`lua`](man/lua.txt) | Lua 5.4: a prompt, or run `.lua` programs. Built by TinyCC; optional download. |
| [`awk`](man/awk.txt) | The One True AWK: find lines and work with their fields. Built by TinyCC; optional download. |
| [`basic`](man/basic.txt) | Interactive BASIC with GW-BASIC/BASICA and Commodore 64 BASIC V2 compatibility features: graphics (`SCREEN`, `LINE`, `CIRCLE`, `PAINT`, `DRAW`), files, `PRINT USING`, `ON ERROR`, and `-slow` for C64 speed. Loads text, C64 PRG, and tokenized GW-BASIC files. |
| [`chat`](man/chat.txt) | CPU inference for supported Qwen2/Qwen3 GGUF models, with local file and programming tools; `-say` speaks replies as they're written, `-paddy` answers as the hey paddy assistant. Requires model files. |
| [`gpuchat`](man/gpuchat.txt) | Experimental NVIDIA GPU inference using llm.asm kernels; Qwen3-4B unless you name another (`gpuchat 8b`). Optional hardware build and downloads. |
| [`whisper`](man/whisper.txt) | Speech to text from a `.wav` or `.mp3` file with OpenAI's Whisper models: beam search, translation to English, and `-gpu` on the NVIDIA build. Requires model files. |
| [`say`](man/say.txt) | Speak text offline with Kyutai's Pocket TTS and eight voices; `-default` sets the voice for `say`, `chat`, and `gpuchat`. Requires the voice from `make fetch`. |
| [`rec`](man/rec.txt) | Record from the built-in digital microphones (through Intel's audio DSP) into a 16 kHz `.wav` (or `.mp3`, with `-mp3`) for `whisper`, raised to a normal speaking level. ThinkPad build. |
| [`wake`](man/wake.txt) | Listen for "hey paddy" at the shell prompt; what follows is written down by whisper, answered by gpuchat (Qwen3-4B, kept ready on the GPU) and spoken as it's written. Off by default. ThinkPad build. |
| [`listen`](man/listen.txt) | Play `.wav` and `.mp3` files, folders and playlists: title and artist from the tags, shuffle, repeat, pause, skipping, and volume. |
| [`view`](man/view.txt) | Look at pictures (JPEG, PNG, WebP, animated GIF, BMP and more): a folder at a time, zoom, turn, and slideshows; phone photos are turned upright. Requires stb_image from `make fetch`. |
| [`paint`](man/paint.txt) | Draw with the keyboard (or a mouse, where the firmware has one): brush, lines, boxes, ovals, fill, text, 16 colours and undo; saves `.png`. Requires stb_image from `make fetch`. |
| [`diary`](man/diary.txt) | Encrypted journal with notebooks, tags, calendar browsing, search, “on this day,” and spell checking (F7). |
| [`bible`](man/bible.txt) | Read and search KJV, ASV, and Douay–Rheims, including side-by-side reading, and reads chapters aloud with the `say` voice. Requires downloaded texts. |
| [`wiki`](man/wiki.txt) | Read Wikipedia offline from Kiwix `.zim` files in `/data/wikipedia`: search titles, follow links, go back, jump to sections, random articles, and the pictures in the page (or full screen). Requires the zstd decoder from `make fetch`, and a `.zim` from download.kiwix.org. |
| [`cal`](man/cal.txt) | A calendar for this month, a chosen month, or a whole year. |
| [`calc`](man/calc.txt) | A calculator with Standard, Scientific, Programmer (HEX/DEC/OCT/BIN, bit keypad), Graphing and Date modes, twelve unit converters, memory and history. |

### The arcade

| Game | What you're playing |
| --- | --- |
| [`aliens`](man/aliens.txt) | Shoot the marching invaders before they land. |
| [`blocks`](man/blocks.txt) | Rotate falling shapes and clear complete lines. |
| [`bricks`](man/bricks.txt) | Paddle, ball, and a wall waiting to be smashed. |
| [`defend`](man/defend.txt) | Intercept falling missiles and protect your cities. |
| [`flow`](man/flow.txt) | Lay a path of pipes through a garden before the water arrives. |
| [`gems`](man/gems.txt) | Swap neighbouring gems to line up three of a kind; cascades, bomb and rainbow gems, relax or timed. |
| [`lander`](man/lander.txt) | Manage throttle, angle, and fuel for a gentle landing. |
| [`leap`](man/leap.txt) | Run and jump through snowy lands with Pip the penguin. |
| [`mine`](man/mine.txt) | Explore a seeded 256×64×256 land of forests, beaches, snowy mountains, desert and floating islands, with mouse look, caves, ore veins, friendly animals, day and night, lantern light, a map and 2x zoom. Hunt for treasure chests in ruined towers and caves. Build freely with 55 materials, including doors, ladders, fences and running water, or choose survival: mine and craft everything yourself, with better pickaxes, hearts and food. Sleep in your own bed, keep things in storage boxes, grow wheat and berries, and bake bread, pies and cake. Silly visitors come at night, to bop with a sword or wand until they giggle home; quiet survival leaves them out. Lantern links travel between outposts. New and Load menus keep as many worlds as you like. |
| [`marbles`](man/marbles.txt) | Shoot marbles into a chain rolling down a spiral; three of a colour vanish, and gaps close into chain reactions. |
| [`pinball`](man/pinball.txt) | Flippers, bumpers, drop targets, a saucer, and multiball. |
| [`gbc`](man/gbc.txt) | A Game Boy and Game Boy Color for the games you own: put `.gb`/`.gbc` files in `/home/roms`. Battery saves, save states, speed from 0.5x to MAX. |
| [`play`](man/play.txt) | A keyboard playground for little kids. Type `bye` to leave. |
| [`rocks`](man/rocks.txt) | Fly, thrust, shoot, and break drifting rocks into smaller problems. |
| [`spacecap`](man/spacecap.txt) | Space Capital: trade cargo across 22 stations, dogfight pirates in real time, pay off Grandma's debt, and raise the capital to buy Docking Ring 7. Ten save slots. |
| [`snake`](man/snake.txt) | Eat, grow, and try not to become your own worst enemy. |
| [`tanks`](man/tanks.txt) | Artillery duels with angle, power, and wind; computer or two-player. |
| [`tennis`](man/tennis.txt) | A paddle duel against the computer, first to seven. |
| [`tread`](man/tread.txt) | Drive and fight in a 3D wireframe tank battlefield. |

### Files and the shell

| Command | What it does |
| --- | --- |
| [`help`](man/help.txt), `man` | List commands or read a manual. Built into the shell. |
| [`cd`](man/cd.txt) | Change directory; `cd ~` returns home. Built into the shell. |
| [`jobs`](man/jobs.txt) | `cmd &` runs a program without a pane; Ctrl+Z stops the one in a pane and makes it a job; `jobs` lists them, `fg` brings one back, `bg` lets a stopped one go on. Built into the shell. |
| [`ls`](man/ls.txt) | List files; `-l` includes sizes. |
| [`cat`](man/cat.txt) | Print a file. |
| [`more`](man/more.txt) | Read a file or piped text one screen at a time. |
| [`head`](man/head.txt) | Show the first lines of a file. |
| [`tail`](man/tail.txt) | Show the last lines of a file. |
| [`grep`](man/grep.txt) | Find matching lines, with case, numbering, inversion, and count options. |
| [`wc`](man/wc.txt) | Count lines, words, and bytes. |
| [`sort`](man/sort.txt) | Put lines in order: reverse, by number, ignoring case, or unique. |
| [`uniq`](man/uniq.txt) | Drop repeated lines, or count them. |
| [`tr`](man/tr.txt) | Change or delete characters (`tr a-z A-Z`). |
| [`echo`](man/echo.txt) | Print words, e.g. into a file with `>>`. |
| [`hexdump`](man/hexdump.txt) | Inspect a file's bytes in hexadecimal. |
| [`cp`](man/cp.txt) | Copy a file. |
| [`mv`](man/mv.txt) | Move or rename a file or folder. |
| [`del`](man/del.txt) | Delete a file or empty directory. |
| [`mkdir`](man/mkdir.txt) | Create a directory. |
| [`df`](man/df.txt) | Show used and free space on the boot drive. |
| [`clear`](man/clear.txt) | Clear the console. |
| [`date`](man/date.txt) | Show the date and time. |

Familiar aliases work too: `rm`, `dir`, `edit`, `cls`, `less`, `type`, `rename`, `ren`,
and `calendar`. Use pipes and redirection to put the pieces together:

```text
help | more
ls -l > files.txt
cat files.txt | grep .c
```

### Hardware and system tools

| Program | What it does |
| --- | --- |
| [`sysinfo`](man/sysinfo.txt) | CPU, memory, firmware, display, and boot-drive information. |
| [`mem`](man/mem.txt) | Available RAM; `-v` shows the firmware memory map. |
| [`screen`](man/screen.txt) | Choose shell and game resolutions, or test the display. |
| [`keytest`](man/keytest.txt) | Highlight held keys and show press/release events for PS/2, USB, or firmware input. |
| [`turbo`](man/turbo.txt) | Request higher CPU performance on supported hardware. |
| [`volume`](man/volume.txt) | Show or set how loud sound is, from 0 to 10; kept across restarts. |
| [`term`](man/term.txt) | Six terminals, like Linux's text consoles: Alt+F1..F6 (or Ctrl+B then 1..6) switch, and programs keep running in the ones you aren't looking at. Split any of them into panes, like tmux (Ctrl+B % or "), each titled with what it's doing. `term` lists what each is doing. |
| [`ps`](man/ps.txt) | What's running in each pane (its CPU share and time) and the services. `ps -w` keeps the list up to date, like top, and ends a program or stops a service with a key. |
| [`kill`](man/kill.txt) | End the program in a pane, by its ID in `ps` (a pane at its prompt closes), or stop a service by its name. |
| [`service`](man/service.txt) | The services (voiced, micd, whisperd, chatd, gpuchatd): which are running, how far loaded and their memory; start, stop or restart one. |
| [`battery`](man/battery.txt) | Battery charge, charging or not, time left and wear (`-watch` keeps it up to date); `help battery` also explains the shell's status bar. ThinkPads for now. |
| [`probe`](man/probe.txt) | Report the hardware (PCI, USB, ACPI, sound codecs, and more) to `/home/probe.txt`. |
| [`dsp`](man/dsp.txt) | Load Intel's signed Sound Open Firmware onto the audio DSP and report what it says (a diagnostic; `micd` and `rec` do this themselves). ThinkPad build. |
| [`config`](man/config.txt) | TryonOS's settings in menus: what starts with TryonOS, hey paddy, sound, screen, and what's running now. |
| [`micd`](man/micd.txt) | Keeps the built-in mics recording in the background (the last 30 s, in memory) for `rec` and `wake`; started with hey paddy (or `config` Startup). ThinkPad build. |
| [`voiced`](man/voiced.txt) | Keeps the `say` voice loaded in the background; started with hey paddy (or `config` Startup). Typing it starts it, or shows its progress. |
| [`gpuchatd`](man/gpuchatd.txt) | Keeps Qwen3-4B ready on the NVIDIA GPU for `wake` (the CPU if the GPU won't start), so hey paddy answers at once; `gpuchat` borrows its copy of the model. Started with hey paddy (or `config` Startup). ThinkPad build. |
| [`chatd`](man/chatd.txt) | The same on the CPU, for `wake ai chat 0.6b`. ThinkPad build. |
| [`whisperd`](man/whisperd.txt) | Keeps whisper (tiny.en, or the model `wake whisper` names) loaded in the background for `wake`; started with hey paddy (or `config` Startup). ThinkPad build. |
| [`gpu`](man/gpu.txt) | Inspect graphics hardware, save a VBIOS, and exercise NVIDIA GPU startup. Optional build. |
| [`reboot`](man/reboot.txt) | Restart the computer. |
| [`off`](man/off.txt) | Power off. |

`help credits` shows the project's [credits and included license notices](man/credits.txt).

### Speech

`say` speaks offline using Kyutai Pocket TTS, with eight selectable voices.
`make fetch` offers its weights and voices (or `make fetch-voice` gets just them) into
git-ignored `models/`; normal builds do not download speech assets. `voiced` (started with hey paddy,
or by `config`'s Startup) loads the voice in the background, so speaking starts quickly
without holding up the shell; the speech maths runs on every core with AVX2, and playback
begins while the rest of the sentence is still being made. Run `say -list`, then
`say -default marius` (or use `config`'s Sound menu) to save the voice used by `say`,
`chat`, and `gpuchat`. In either chat program, `/say on` (or `-say`) enables spoken
replies, each sentence spoken as soon as it's written; `/say` reads the last reply, and
`/voice NAME` selects a session override.

`whisper talk.wav` transcribes a recording; any `.wav` works, and it converts to 16 kHz mono
itself. `make fetch` offers its models, from tiny.en (quick, what hey paddy uses) to
large-v3. Turn an `.mp3` into a `.wav` on a Mac first:
`afconvert -f WAVE -d LEI16@16000 -c 1 talk.mp3 talk.wav`. On the ThinkPad build, `rec`
records from the built-in microphones straight into a `.wav` for it. See
[setup, licenses, and limits](docs/voice.md).

**Hey paddy.** `wake on` (or `config`'s Hey Paddy menu) starts listening while the shell
waits at its prompt. Say "hey paddy" and a question: `whisper` writes it down, the AI
answers as Paddy (short spoken answers; `-paddy` in chat and gpuchat, or your own
instructions in `/home/.paddy.txt`), and the answer appears and is spoken as it's written.
Qwen3-4B on the GPU answers by default; `wake ai chat 0.6b` uses the CPU instead. Everything
it needs is kept loaded in the background, and only while hey paddy is on: `micd` (the
microphones), `whisperd`, `gpuchatd` or `chatd`, and `voiced`. Nothing starts at boot
unless hey paddy is on or `config`'s Startup says so.

## Supported hardware

TryonOS has two kinds of hardware support. Most of it comes from the PC's own UEFI firmware,
which works on almost any x86-64 PC. A few things have TryonOS's own drivers, and those are
written for one laptop: the **Lenovo ThinkPad X1 Extreme Gen 5** with an NVIDIA GeForce RTX
3050 Ti. They're only built with `PROFILE=thinkpad`.

**On any x86-64 PC (UEFI, or legacy BIOS through `make usb-bios`), through the firmware:**

| What | How |
| --- | --- |
| Screen | The firmware's graphics output (GOP): text, pictures and games at any resolution it offers |
| Keyboard | The firmware's keyboard; games also read PS/2 and USB boot keyboards directly for held keys |
| The USB stick | The firmware's Block I/O and FAT32 drivers; TryonOS's own exFAT on top |
| CPU | All cores (`chat`, `whisper`); AVX2 for the fast paths |
| Sound | The PC speaker only: beeps and tunes, which many modern laptops don't wire to anything |
| Mouse | Only where the firmware offers one (`paint`); many don't |

**ThinkPad X1 Extreme Gen 5 only (`PROFILE=thinkpad`), TryonOS's own drivers:**

| What | The hardware it's written for | Driver |
| --- | --- | --- |
| Speakers and headphones | Intel HD Audio controller (8086:51c8, Alder Lake) with a Realtek ALC287 codec | `src/drivers/sound/hda/` |
| Built-in microphones | Two digital mics on Intel's audio DSP (cAVS 2.5, Tiger Lake / Alder Lake), running Intel's Sound Open Firmware (`sof-adl.ri`) | `src/drivers/sound/sof/` |
| GPU for `gpuchat` and `whisper -gpu` | NVIDIA Ampere (GA10x; tested on the RTX 3050 Ti Laptop GPU) with NVIDIA's GSP firmware from driver 610.43.02 | `src/drivers/gpu/nvidia/` |

**Other computers need other drivers.** The ThinkPad drivers aren't general drivers for
these kinds of hardware:

- **Sound:** the HD Audio driver switches on every speaker and headphone pin a codec reports,
  so other Intel HD Audio machines may play sound. Laptops whose speakers sit behind a smart
  amplifier (Cirrus Logic, TI and others) or need codec-specific settings will stay silent
  until someone writes support for them. AMD's audio, USB audio, and Intel's newer SoundWire
  designs need drivers of their own.
- **Microphones:** only that DSP generation and its firmware file, with that microphone
  setup. Other laptops' mics, a headset jack, or a USB microphone need new drivers. Without
  one, `whisper` still works from recorded `.wav` and `.mp3` files.
- **GPU:** only NVIDIA Ampere chips, with that firmware version. Other NVIDIA generations,
  AMD and Intel graphics can't run `gpuchat` or `whisper -gpu`; `chat` and `whisper` run the
  same models on the CPU instead.
- **Battery, Wi-Fi, Bluetooth, webcams, fingerprint readers, card readers:** not supported on
  any machine. TryonOS has no networking by design.

New drivers go in their own folders under [`src/drivers/`](src/drivers/README.md), behind a
Makefile switch like `HDA=1` and `NVIDIA=1`, so the plain build stays for any PC.
`probe` (`help probe`) writes a report of a machine's hardware to `/home/probe.txt`, which is
where a new driver starts.

## The llm.asm connection

TryonOS was inspired by **[llm.asm](https://github.com/alesha-pro/llm.asm)**, Alexey Fateev's
exploration of an AI operating system and GPU inference close to the hardware. Seeing
that project bring up a machine and run a model directly helped spark this one.

That connection goes beyond inspiration. TryonOS's optional NVIDIA driver includes C
ports and adaptations of llm.asm's GPU startup and communication code, and `gpuchat`
uses selected llm.asm assembly kernels for inference. TryonOS builds its own shell,
apps, games, and runtime around that work.

**Credit where it's due:** the GPU path owes a great deal to llm.asm. Its MIT copyright
and permission notice is preserved in [third_party/llm.asm/LICENSE](third_party/llm.asm/LICENSE), with a
[file-by-file driver attribution](src/drivers/gpu/nvidia/README.md). Downloaded sources
are pinned to a specific upstream commit by [`make fetch`](tools/fetch.sh).



## Take it for a spin

The current build workflow is for **macOS with Homebrew**. It uses Clang/LLD to build
x86-64 EFI programs, NASM for the optional GPU kernels, and QEMU for emulation.

```sh
git clone https://github.com/tryonlinux/tryonos.git
cd tryonos
brew install llvm lld qemu nasm python zstd

# Ask which optional dependencies/data to download.
make fetch

# Build and boot a disk image in QEMU.
make run
```

`make fetch` asks before each download and verifies the selected files against pinned
SHA-256 hashes. You can skip models (chat, whisper, and the say voice), Bible texts, classic
BASIC games, and NVIDIA and Intel firmware.
The classic BASIC games (Super Star Trek, Hammurabi, Lunar and others) are there too.
Choose TinyCC if you want the C compiler, and Lua and awk too if you want them (they're built
with TinyCC; awk needs `bison`, which macOS has). Choose minimp3 and shine for `.mp3` in
`listen`, `whisper` and `rec`, stb_image (and simplewebp, for WebP) for `view` and `paint`, zstd's
decoder for `wiki`, and SCOWL's dictionary for spell checking in `tvim` and `diary`. The default PC build does not need NVIDIA or
llm.asm's GPU kernels.

Useful host commands:

| Command | What it does |
| --- | --- |
| `make` | Build the shell, programs, manuals, and BIOS boot files. |
| `make image` | Create or update `build/usb.img`. |
| `make run` | Boot the image with UEFI in QEMU. |
| `make run-bios` | Boot it with QEMU's legacy BIOS. |
| `make run QEMU_KEYS='-device qemu-xhci -device usb-kbd'` | Add an emulated USB keyboard. |
| `make run CPUS=2 MEM=2G` | Use fewer emulated CPUs and less RAM. |

In the QEMU window, **⌘F** toggles fullscreen; **Control–Option–G** releases the mouse.
Close QEMU before updating the disk image it is using.

At the TryonOS prompt:

```text
help
help leap
leap
pinball
texty hello.c
tcc /home/examples/hello.c
basic /home/examples/test1.bas
chat -list
config
```

`help` lists the programs actually installed in your build. `help <name>` or `man <name>`
opens a program's manual. Most games use arrows or WASD, Space, **P** to pause, **M** for
sound, and **Q** or **Esc** to quit; each game's manual has the exact controls.

### Boot a real PC

Use a FAT32 USB stick (or an exFAT one, below) and copy the build onto its mounted volume:

```sh
make usb USB=/Volumes/TRYONOS
```

Eject it, plug it into the PC, and choose it from the firmware's boot menu. The EFI
executables are unsigned, so Secure Boot must permit them. For a legacy BIOS machine,
the additional `make usb-bios DISK=/dev/diskN` step installs boot sectors; check the
device carefully, since that command writes to the selected disk.

FAT32 can't hold a file over 4 GB. For bigger files (an offline Wikipedia, a big model),
`make usb-format DISK=/dev/diskN` erases the stick and makes it exFAT: a small FAT32
partition `BOOT` that PCs boot from (shown as `/boot`; with room before it for the BIOS
boot code), and an exFAT partition `TRYONOS` with everything else, which becomes `/`.
Big things go in `/data`, a folder each (`/data/models`, `/data/wikipedia`). Then
`make usb USB=/Volumes/TRYONOS` (it fills `BOOT` too) and `make usb-bios` as above.

The optional ThinkPad/NVIDIA build is:

```sh
make usb PROFILE=thinkpad USB=/Volumes/TRYONOS
```

This enables `gpu` and, when NASM is available, `gpuchat`. Fetch their llm.asm sources
and NVIDIA firmware first. The GPU work targets Ampere/RTX 30 hardware and has been
developed around a ThinkPad X1 Extreme Gen 5 with an RTX 3050 Ti. It is not a general
NVIDIA driver. See [`help gpu`](man/gpu.txt) and [`help gpuchat`](man/gpuchat.txt).

The same profile turns on Intel HD Audio (`HDA=1`): sound through the laptop's speakers,
and the built-in microphones. Those microphones sit behind Intel's audio DSP, which only
runs Intel-signed firmware, so `make fetch` offers Intel's Sound Open Firmware release
(pinned and checked like everything else) and `make usb` copies it to `/sof`. Then `rec`,
`micd`, and hey paddy work; see [`help rec`](man/rec.txt) and [`help wake`](man/wake.txt).

## Under the hood

TryonOS currently runs its programs one at a time in the firmware environment. On UEFI
machines it uses boot services for files, memory, and devices. On BIOS machines, its
bridge supplies the subset of those interfaces that the programs need. EFI applications
share a small runtime for console output, graphics, sound, files, timing, and input.

| Path | What's there |
| --- | --- |
| [`src/os.c`](src/os.c) | Shell, command editing, completion, and help. |
| [`src/lib.c`](src/lib.c), [`src/lib.h`](src/lib.h) | Shared runtime and firmware interfaces. |
| [`src/con.c`](src/con.c) | Fast pixel-backed text console (programs can set its colours and put pictures among the text) and the original T-through-O boot logo. |
| [`src/gfx.c`](src/gfx.c), [`src/gfx.h`](src/gfx.h) | Shared drawing and game helpers. |
| [`src/keys.c`](src/keys.c) | Scoped direct keyboard input, held state, events, and firmware handoff. |
| [`src/bin/`](src/bin/) | Standalone programs, including `apps/`, `games/`, and `system/`. |
| [`src/bios/`](src/bios/) | Legacy boot code and the BIOS-to-UEFI-style bridge. |
| [`src/drivers/`](src/drivers/) | BIOS, FAT32, console, PC hardware, HD Audio, Intel's audio DSP (Sound Open Firmware's loader and IPC, for the built-in mics), and optional NVIDIA support. |
| [`src/voice/`](src/voice/) | `say`'s speech, kept loaded by `voiced` and streamed a sentence at a time. |
| [`src/tcc/`](src/tcc/) | TinyCC integration, C library, headers, and program startup. |
| [`third_party/llm.asm/`](third_party/llm.asm/) | Documentation/license for the GPU assembly fetched from upstream. |
| [`src/crypto.c`](src/crypto.c) | Cryptographic primitives used by the diary. |
| [`src/exfat.c`](src/exfat.c) | exFAT, read and write, for sticks with no 4 GB file limit (plain C that also builds on the Mac). |
| [`src/spell.c`](src/spell.c) | Spell checking and suggestions for `tvim` and `diary`, from `/dict/words.txt` ([`tools/words.py`](tools/words.py) makes it from SCOWL's dictionary, from `make fetch`). |
| [`src/image/`](src/image/) | Pictures for `view`, `paint` and `wiki`: stb_image reads them, simplewebp reads WebP, stb_image_write saves PNGs (from `make fetch`). |
| [`src/wiki/`](src/wiki/) | Kiwix `.zim` files for `wiki`: the directory, title index and clusters, unpacked by zstd's educational decoder (from `make fetch`). |
| [`src/mp3/`](src/mp3/) | `.mp3` for `listen`, `whisper` and `rec`: minimp3 decodes, shine encodes (both from `make fetch`). |
| [`src/gbc/`](src/gbc/) | The Game Boy: CPU, memory and cartridges, picture, and sound, in plain C that also builds on the Mac. |
| [`man/`](man/) | The manuals shown by `help`. |
| [`examples/`](examples/) | C and BASIC programs to try and modify. |
| [`tests/`](tests/) | Host tests, QEMU automation, and regression checks. |

Host-side tools live in [`tools/`](tools/): `fetch.sh` downloads pinned dependencies;
`fetch_voice.py` downloads the pinned speech model and voices (for `make fetch`, or
`make fetch-voice` alone);
`diary.py` exports diary vaults; `zim_extract.py` makes a small `.zim` for testing `wiki` (a few
articles and their pictures, from a big `.zim` or from en.wikipedia.org); `gguf_info.py` inspects model files; `bible_convert.py`
converts Bible texts; `vbios_info.py` inspects saved VBIOS data; `nvidia_boot.py` packages
the GPU boot components; `usb_bios.sh` installs the legacy boot code; `usb_format.sh` (`make usb-format`) lays a stick out
as FAT32 `/boot` plus exFAT `/`; and `mic_capture.sh`
collects, on Linux, what the audio DSP and its microphones do there (for comparison).

### Checks you can run

```sh
make keys-test                 # keyboard parsing, state, repeat, and cleanup
make crypto-test               # cryptographic checks against reference vectors/tools
make gbc-test                  # gbc's emulator against Game Boy test ROMs (make fetch gets them)
make exfat-test                # exFAT vs disk images macOS writes; fsck_exfat on what TryonOS writes
python3 tests/keys_qemu.py      # PS/2 and USB events, then restored shell input
python3 tests/mine_qemu.py      # building, crafting, survival, save/load, movement and shell handoff

make keys-graphics-build
python3 tests/keys_qemu.py auto --game  # movement, a real jump, release, and shell handoff
```

The QEMU keyboard tests use disposable disk directories under `build/`, not your normal
`build/usb.img`. Cryptographic reference tests require their host tools, including OpenSSL;
see [`tests/crypto_test.py`](tests/crypto_test.py). `make host` and `make host-whisper` build
`chat` and `whisper` as native host executables for faster development outside QEMU
(`build/host/chat 0.6b -paddy -p "what time is it"` tries Paddy's instructions).

## Test machines

| Machine | What we've tested |
| --- | --- |
| **Lenovo ThinkPad X1 Extreme Gen 5 — NVIDIA GeForce RTX 3050 Ti** | Physical hardware development machine. NVIDIA GPU startup, a test compute kernel, and `gpuchat` with Qwen3 0.6B, 4B, and 8B (split between GPU and CPU) have passed on this laptop, along with CPU `chat` with Qwen3-8B, `tcc`, `turbo`, `screen size`, HD Audio sound through the speakers, `say`, and direct keyboard input on the internal PS/2 and an external USB keyboard. The built-in digital microphones work through Intel's audio DSP with Sound Open Firmware: `rec` recordings, `micd` in the background with the speakers still working, and hey paddy heard and written down by `whisper`, then answered and spoken by CPU `chat` (0.6B). Hey paddy with Qwen3-4B kept on the GPU (`gpuchatd`) is being tested. |
| **QEMU x86 PC — OVMF (UEFI)** | Development and game testing, including PS/2 and USB keyboard press/release events, movement and jumping, clean keyboard handoff back to the shell, `config`'s menus, and SpaceCap. |
| **QEMU x86 PC — SeaBIOS (legacy BIOS)** | Legacy boot path. |

The Core 2 PC and Compaq Armada are planned hardware targets; physical boot testing is
still pending. A successful test on one machine does not imply every feature works on it.

## What's experimental

This is a growing hobby OS. Programs run with full machine access: a bad pointer can
crash the system. BASIC compatibility is a useful subset, not complete PC or C64 emulation.
Sound plays through Intel HD Audio in the ThinkPad build and through the PC speaker
elsewhere, which many modern laptops cannot play through their built-in speakers. Microphone
input is the ThinkPad build's built-in digital microphones, through Intel's audio DSP (Tiger
Lake / Alder Lake generation, with Intel's signed firmware); there is no other microphone
support, so elsewhere `whisper` works from recorded `.wav` files. NVIDIA support is
hardware-specific, and direct keyboard input has been checked on one laptop so far.

The diary's cryptography has reference tests, but that is not an independent security
audit. Keep backups of anything you care about. Development and disk-image tooling are
currently tailored to macOS; other host platforms need build-workflow changes.

## Credits and licensing

- **TryonOS:** Jordan Tryon, [MIT](LICENSE).
- **llm.asm:** Alexey Fateev (alesha-pro), [MIT](third_party/llm.asm/LICENSE). Both an inspiration
  and a source of adapted GPU driver code and inference kernels.
- **Whisper:** OpenAI, [MIT](https://github.com/openai/whisper/blob/main/LICENSE). `whisper` runs
  its speech models (downloaded separately by `make fetch`), written again from Whisper's published design and decoding rules.
- **whisper.cpp:** Georgi Gerganov and the ggml authors,
  [MIT](https://github.com/ggml-org/whisper.cpp/blob/master/LICENSE). `whisper` reads its
  `ggml-*.bin` model files and was checked against it word for word.
- **Pocket TTS C engine:** the PocketTTS C contributors,
  [MIT](third_party/pocket-tts/LICENSE). `say` uses it, ported to TryonOS; the changes are listed in
  [TRYONOS.md](third_party/pocket-tts/TRYONOS.md).
- **Pocket TTS model and voices:** Kyutai. Downloaded separately by `make fetch`; CC BY 4.0
  for the model, and per-voice licences (two voices are non-commercial). See `help credits`.
- **TinyCC:** Fabrice Bellard and contributors, [LGPL 2.1](third_party/tinycc/COPYING).
  Downloaded separately and built with the integration in `src/tcc/`.
- **Lua 5.4.9:** Lua.org, PUC-Rio, [MIT](third_party/lua/LICENSE). Downloaded separately; built
  unchanged by TinyCC with `src/lua/config.h`.
- **The One True AWK:** Aho, Weinberger and Kernighan, [Lucent's licence](third_party/awk/LICENSE),
  from FreeBSD's copy. Downloaded separately; built unchanged by TinyCC.
- **minimp3:** lieff and contributors, [CC0](third_party/minimp3/LICENSE) (public domain).
  Downloaded separately; decodes `.mp3` for `listen` and `whisper`, built unchanged via `src/mp3/`.
- **shine:** Gabriel Bouvigne, Pete Everett, Romain Beauxis and contributors,
  [LGPL 2](third_party/shine/COPYING). Downloaded separately; encodes `.mp3` for `rec`, built
  unchanged (less its AVX2 file) via `src/mp3/`.
- **stb_image and stb_image_write:** Sean Barrett and contributors, [public domain or MIT](third_party/stb/LICENSE).
  Downloaded separately; read pictures for `view` and `paint` and save PNGs, built unchanged via `src/image/`.
- **simplewebp:** Miku AuahDark, from Google's libwebp, [BSD 3-clause](third_party/simplewebp/LICENSE.md)
  (with WebM's patent grant). Downloaded separately; reads WebP pictures, built unchanged via `src/image/`.
- **zstd's educational decoder:** Meta Platforms and contributors, [BSD 3-clause](third_party/zstd/LICENSE).
  Downloaded separately; unpacks `.zim` files for `wiki`, built unchanged via `src/wiki/zstd.c`.
  `make usb` copies the stb, simplewebp and zstd licences to `/man/licences/` on the stick.
- **Wikipedia:** none is included. `wiki` reads Kiwix `.zim` files you download yourself; their
  text is CC BY-SA 4.0 (each article ends with its notice), their pictures under their own licences.
- **SCOWL (the spelling dictionary):** Kevin Atkinson and contributors, [SCOWL's permissive licence](third_party/scowl/README_en_US.txt).
- **Sound Open Firmware:** Intel Corporation, BSD 3-clause. Intel's signed build runs on the
  audio DSP for the built-in microphones; downloaded separately by `make fetch` (its licence
  is copied to `/sof/LICENCE.txt`). The steps that load it follow Zephyr's `cavstool.py`
  (Apache 2.0), and the messages TryonOS sends it follow the layouts in SOF's IPC3 headers
  (Intel, BSD 3-clause), rewritten in TryonOS's own code.
- **Qwen models:** the Qwen team at Alibaba Cloud. Downloaded separately; model licenses
  apply to the selected weights.
- **Optional texts, classic BASIC programs, NVIDIA firmware, and Intel's audio DSP firmware:** fetched separately
  from the sources listed in [`tools/fetch.sh`](tools/fetch.sh), under their respective terms.

Build output, disk images, model weights, NVIDIA and audio DSP firmware, hardware dumps, downloaded
third-party source trees, local build settings, and personal TODO notes are excluded from
Git. This repository contains the source and instructions to build TryonOS; it does not
bundle those external assets.

---

<p align="center"><strong>A prompt. A compiler. A whole computer to figure out.</strong></p>
