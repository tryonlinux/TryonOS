# Drivers

TryonOS programs never talk to hardware: they use `lib.h`, and lib uses UEFI's services
(screen, keyboard, files, clock). On a UEFI PC the firmware gives those. On a PC with only a
BIOS, the **bridge** (`src/bios/bridge.c`) gives them, built from the drivers here.

Each driver talks to one kind of hardware (or to the BIOS) and gives one of a few standard
**shapes**, declared in `driver.h`:

| shape      | what it is                          | drivers now                          |
|------------|-------------------------------------|--------------------------------------|
| `BLOCK`    | a disk: numbered 512-byte sectors   | `bios/disk.c` (int 13h)              |
| `DISPLAY`  | a screen of pixels, in some modes   | `bios/vbe.c` (VESA BIOS)             |
| `KEYBOARD` | key presses                         | `bios/keyboard.c` (int 16h)          |
| `CLOCK`    | the date and time                   | `pc/cmos.c` (the battery clock)      |
| `POWER`    | off and restart                     | `bios/apm.c` (APM, reset ports)      |

Built on the shapes (they don't care which driver is underneath):

- `fs/fat.c`: FAT32 on any `BLOCK`, given as UEFI's file protocol
- `console/textscreen.c`: a text console on any `DISPLAY`, given as UEFI's text output
- `pc/timer.c`: timing from the CPU's cycle counter

## Folders

- `bios/`: drivers that use the BIOS (only on BIOS PCs). They work everywhere a BIOS does,
  including USB disks and keyboards (the BIOS hides the USB part), but they're slow-ish and
  can't do everything (no key releases, no sound).
- `pc/`: drivers for hardware every PC has (ports 0x40-0x71: timer, clock, speaker).
- `fs/`, `console/`: built on the shapes.
- Later, for hardware itself: `storage/` (ATA, AHCI, NVMe, USB), `input/` (a PS/2 keyboard
  with key releases), `sound/` (Sound Blaster, HD Audio), `video/` (a real GPU),
  `power/` (ACPI). A `pc/pci.c` to find devices on the PCI bus comes first for most of them.

## Adding a driver

1. Pick the shape it gives (or add a new shape to `driver.h` if it's a new kind of thing,
   like `SOUND`).
2. Write `src/drivers/<folder>/<name>.c` with one function that finds the hardware and
   returns the shape, or 0 if it isn't there: `BLOCK *ahci_disk(void)`. Start the file with
   a comment saying what it drives and on which machines.
3. Declare it in `driver.h`, and try it in `bridge_main` before the fallback: e.g.
   `BLOCK *disk = ahci_disk(); if (!disk) disk = bios_disk(drive);`
4. The Makefile builds every `src/drivers/*/*.c` into the bridge; nothing else to change.

Drivers that UEFI machines need too (sound, say: UEFI has none) would go into lib (or a
program) the same way, using `driver.h`'s port helpers; the shape stays the same.

## Rules

- Small and readable: a driver does the common case well, and says what it doesn't do.
- Never write to a disk except through the file system on the disk TryonOS booted from.
- Memory for the BIOS has to be below 1 MB: use `LOW_BUF` (64 KB) and `bios_int`.

## Drivers for programs

Some drivers are used by a program rather than by the BIOS bridge; they live here too, and
use lib.h. The Makefile's `EXTRA_<program>` lists the files a program links in.

- `gpu/nvidia/`: NVIDIA Ampere GPUs (RTX 30), used by `gpu start` and `gpuchat`. Built in stages (TODO.md,
  the GPU entry). Stage 1, `fwsec.c`: finds FWSEC in the VBIOS and runs it for FRTS.
  Stage 2, `gsp.c`: boots NVIDIA's firmware on the GSP, talking to it through `msgq.c`.
  Stages 3 and 4, `compute.c`: a channel, our own GPU page tables, a first GPU program.
  `start.c` finds the GPU and runs stages 1 to 3; `gpuchat` then runs llm.asm's model code
  on it (third_party/llm.asm), using `compute.c`'s memory, copy and submit functions.
  `falcon.c` runs programs on the GPU's small processors; `pciio.c` gets memory the GPU
  may reach by DMA (past the IOMMU); `vtd.c` says whether DMA protection is on.
  NVIDIA's firmware files are never part of TryonOS: see `nvidia/README.txt` (not in git).
