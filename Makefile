CC    := $(shell brew --prefix llvm)/bin/clang
OVMF  := $(shell brew --prefix qemu)/share/qemu/edk2-x86_64-code.fd
IMG   ?= build/usb.img
IMG_SIZE ?= 2g
MEM   ?= 4G
QEMU_KEYS ?=
# QEMU: CPUS emulated CPUs, each on its own Mac core (thread=multi), the newest emulated Intel
# CPU (with AVX2), and a big cache of translated code. 4 keeps the Mac cool; for full speed
# use every core: make run CPUS=12
CPUS  ?= 4
QEMU_FAST := -smp $(CPUS) -accel tcg,thread=multi,tb-size=2048 -cpu max
MNT   := build/mnt

CFLAGS  := --target=x86_64-unknown-windows -ffreestanding -fshort-wchar -mno-red-zone \
           -fno-stack-protector -mno-stack-arg-probe -fno-math-errno -nostdlib -O2 -Wall -Wextra \
           -ffunction-sections -fdata-sections $(TEST)
# TEST=-DLANDER_TEST (with make -B) builds a program's test setup, for trying it in QEMU.
TEST    ?=
LDFLAGS := -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_application
# /bin's programs start in lib.c's lib_entry, which calls efi_main: a killed one (ps, kill)
# leaves through there.
APP_LDFLAGS := -DLIB_ENTRY -fuse-ld=lld -Wl,-entry:lib_entry -Wl,-subsystem:efi_application
LIB     := src/drivers/sound/hda/hda.c src/keys.c src/lib.c src/exfat.c src/lib.h src/efi.h src/math.c src/gfx.c src/gfx.h src/bin/games/game.h src/bin/games/pip.h

OS    := build/EFI/BOOT/BOOTX64.EFI
# Programs: src/bin/x.c is /bin/x.efi on the stick, src/bin/games/x.c is /bin/games/x.efi, and
# so on (apps, system, games). Their second names (rm for del ...) are in lib.c's find_program.
PROGS := $(patsubst src/bin/%.c,build/bin/%.efi,$(wildcard src/bin/*.c src/bin/*/*.c))

# Hardware drivers are optional, each in its own folder under src/drivers: a plain `make` is
# TryonOS for any PC. A profile turns on the ones a machine needs; put yours in config.mk
# (git-ignored), e.g. PROFILE := thinkpad, or give it each time: make usb PROFILE=thinkpad
#   NVIDIA=1   src/drivers/gpu/nvidia: the gpu and gpuchat programs (RTX 30 GPUs; needs nasm,
#              and NVIDIA's firmware from make fetch on the stick)
#   HDA=1      src/drivers/sound/hda: game sound through Intel HD Audio (speakers, headphones)
#              instead of the PC speaker. Switching it needs a rebuild: make -B
# tcc, the C compiler (src/tcc), if make fetch has downloaded TinyCC's source
TINYCC   := third_party/tinycc
TCC      := $(if $(wildcard $(TINYCC)/libtcc.c),build/bin/tcc/tcc.efi)
# Lua (src/lua), if make fetch has downloaded its source too: built by TinyCC (cross) against
# tcc's C library, like a program tcc -o makes
LUA_DIR  := third_party/lua
LUA      := $(if $(and $(TCC),$(wildcard $(LUA_DIR)/src/lua.h)),build/bin/lua.efi)
# awk (the One True AWK), the same way, if it's downloaded and bison is here
AWK_DIR  := third_party/awk
AWK      := $(if $(and $(TCC),$(wildcard $(AWK_DIR)/awkgram.y),$(shell command -v bison)),build/bin/awk.efi)

-include config.mk
PROFILE ?= pc
ifeq ($(PROFILE),thinkpad)
NVIDIA ?= 1
HDA ?= 1
endif
NVIDIA ?= 0
HDA ?= 0
ifeq ($(HDA),1)
CFLAGS += -DHDA
endif
ifneq ($(NVIDIA),1)
PROGS := $(filter-out build/bin/system/gpu.efi build/bin/apps/gpuchat.efi build/bin/system/gpuchatd.efi,$(PROGS))
endif
ifneq ($(HDA),1)
PROGS := $(filter-out build/bin/system/dsp.efi build/bin/system/micd.efi build/bin/system/whisperd.efi build/bin/system/chatd.efi build/bin/apps/rec.efi build/bin/apps/wake.efi,$(PROGS))
endif
ifeq ($(shell command -v nasm),)
PROGS := $(filter-out build/bin/apps/gpuchat.efi build/bin/system/gpuchatd.efi,$(PROGS))
endif
PAGES := $(patsubst man/%,build/man/%,$(wildcard man/*.txt))

# build/ is laid out like the USB stick: EFI/BOOT/BOOTX64.EFI, bin/, man/
BIOS  := build/bios/mbr.bin build/bios/boot.bin build/bios/bridge.efi
# Spelling (src/spell.c, for tvim and diary): /dict/words.txt, made from SCOWL's en_US Hunspell
# dictionary (make fetch) by tools/words.py. Without it, spell checking says there's no dictionary.
DICT := $(if $(wildcard third_party/scowl/en_US.dic),build/dict/words.txt)
# (plain make builds everything, not this first rule)
.DEFAULT_GOAL := all
build/dict/words.txt: tools/words.py third_party/scowl/en_US.aff third_party/scowl/en_US.dic
	@mkdir -p build/dict
	python3 -I tools/words.py third_party/scowl/en_US.aff third_party/scowl/en_US.dic > $@
	cp third_party/scowl/README_en_US.txt build/dict/LICENSE.txt
all: $(OS) $(PROGS) $(PAGES) $(BIOS) $(TCC) $(LUA) $(AWK) $(DICT)

# ---- booting on BIOS PCs (src/bios, src/drivers): the boot sector, the loader, and the bridge
# (a small stand-in for UEFI). They go in the disk's first MB, before the FAT32 partition:
# sector 0 (mbr.bin, its first 440 bytes), sectors 1-32 (boot.bin), sectors 64-703 (bridge.efi).
LLD      := ld.lld
DRIVERS  := $(wildcard src/drivers/*/*.c)
build/bios/%.bin: src/bios/%.S
	@mkdir -p build/bios
	$(CC) --target=x86_64-elf -c -o build/bios/$*.o $<
	$(LLD) -Ttext=$(if $(filter mbr,$*),0x7c00,0x8000) --image-base=0 --oformat=binary -e start -o $@ build/bios/$*.o
	@size=$$(stat -f%z $@); max=$(if $(filter mbr,$*),440,16384); \
	  [ $$size -le $$max ] || { echo "$@ is $$size bytes: more than $$max"; rm -f $@; exit 1; }
build/bios/bridge.efi: src/bios/bridge.c $(DRIVERS) src/drivers/driver.h src/efi.h
	@mkdir -p build/bios
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:bridge_main -Wl,-subsystem:efi_application \
	  -Wl,-base:0x10000 -Wl,-fixed -Wl,-filealign:0x1000 -o $@ src/bios/bridge.c $(DRIVERS)
	@size=$$(stat -f%z $@); [ $$size -le 327680 ] || { echo "bridge.efi is $$size bytes: more than 320 KB"; rm -f $@; exit 1; }
# Writes them onto a disk image (or a disk) $(1); the partition table in sector 0 is kept.
# The BIOS code goes in the gap before the first partition (sectors 1 to 64 + bridge.efi).
# A disk whose partition starts sooner would have its file system overwritten: skip it.
define install_bios
	@start=$$(od -An -tu4 -j454 -N4 $(1) | tr -d ' '); \
	need=$$(( 64 + ($$(stat -f%z build/bios/bridge.efi) + 511) / 512 )); \
	if [ "$$start" -lt "$$need" ]; then \
	  echo "$(1): its partition starts at sector $$start, before $$need: no BIOS boot code written (UEFI boot still works)"; \
	else \
	  dd if=build/bios/mbr.bin of=$(1) bs=440 count=1 conv=notrunc 2>/dev/null && \
	  dd if=build/bios/boot.bin of=$(1) bs=512 seek=1 conv=notrunc 2>/dev/null && \
	  dd if=build/bios/bridge.efi of=$(1) bs=512 seek=64 conv=notrunc 2>/dev/null && \
	  printf '\200' | dd of=$(1) bs=1 seek=446 conv=notrunc 2>/dev/null; \
	fi
endef

$(OS): src/os.c src/con.c src/tasks.c $(LIB)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ src/os.c src/con.c src/tasks.c src/lib.c src/keys.c src/math.c

# A program can use drivers too: EXTRA_name lists their files (gpu uses the NVIDIA driver)
EXTRA_apps/diary := src/crypto.c src/spell.c
build/bin/apps/diary.efi: src/crypto.c src/crypto.h
# dictation in the editors (src/dictate.c: micd's mics, whisperd's words)
EXTRA_texty := src/dictate.c src/readaloud.c
EXTRA_tvim := src/dictate.c src/spell.c src/readaloud.c
EXTRA_apps/bible := src/readaloud.c
build/bin/texty.efi build/bin/tvim.efi: src/dictate.c src/dictate.h
build/bin/tvim.efi build/bin/apps/diary.efi: src/spell.c src/spell.h
# reading aloud with the say voice (src/readaloud.c, through voiced)
build/bin/texty.efi build/bin/tvim.efi build/bin/apps/bible.efi: src/readaloud.c src/readaloud.h src/voice/voice.h src/voice/settings.h
EXTRA_gpu := $(wildcard src/drivers/gpu/nvidia/*.c)
EXTRA_system/gpu := $(EXTRA_gpu)
build/bin/system/gpu.efi: $(EXTRA_gpu) $(wildcard src/drivers/gpu/nvidia/*.h)
# gpuchat: chat.c with the model run on the GPU by llm.asm's code (third_party/llm.asm), assembled by
# NASM as Windows-style objects. Without NASM (brew install nasm), gpuchat is left out.
LLM      := third_party/llm.asm/00-engine/kernels/sm86/dense
LLM_OBJ  := $(patsubst %,build/llm/%.obj,gpu_model kernels_sm86 gguf_loader sampling math)
LLM_SRC  := $(wildcard $(LLM)/*.asm $(LLM)/*.inc $(LLM)/q4k/* third_party/llm.asm/shared/*)
build/llm/%.obj: $(LLM_SRC)
	@mkdir -p build/llm
	nasm -Werror -f win64 -I$(LLM)/ -Ithird_party/llm.asm/shared/ -o $@ $(firstword $(wildcard $(LLM)/$*.asm third_party/llm.asm/shared/$*.asm))
EXTRA_apps/gpuchat := $(EXTRA_gpu) $(LLM_OBJ)
build/bin/apps/gpuchat.efi: $(EXTRA_apps/gpuchat) src/bin/apps/chat.c src/voice/settings.h $(wildcard src/drivers/gpu/nvidia/*.h)
# gpuchatd: gpuchat (built again) kept ready on the GPU for hey paddy: a UEFI driver that stays loaded
build/bin/system/gpuchatd.efi: src/bin/system/gpuchatd.c src/bin/apps/gpuchat.c src/bin/apps/chat.c $(EXTRA_apps/gpuchat) src/voice/settings.h $(LIB) $(wildcard src/drivers/gpu/nvidia/*.h)
	@mkdir -p build/bin/system
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_boot_service_driver -o $@ $< $(EXTRA_apps/gpuchat) src/lib.c src/keys.c src/math.c src/gfx.c
# whisper -gpu: the driver and our 16-bit tensor-core matmul (built on llm.asm's macros), when
# there are both
build/llm/whisper_sm86.obj: src/drivers/gpu/nvidia/whisper_sm86.asm $(LLM_SRC)
	@mkdir -p build/llm
	nasm -Werror -f win64 -I$(LLM)/ -I$(LLM)/q4k/ -Ithird_party/llm.asm/shared/ -o $@ $<
ifeq ($(NVIDIA),1)
ifneq ($(shell command -v nasm),)
EXTRA_apps/whisper := $(EXTRA_gpu) build/llm/whisper_sm86.obj
CFLAGS_apps/whisper := -DWHISPER_GPU
build/bin/apps/whisper.efi: $(EXTRA_apps/whisper) $(wildcard src/drivers/gpu/nvidia/*.h)
endif
endif
# dsp: Intel's audio DSP running Sound Open Firmware, for the built-in mics (HDA=1 builds only)
SOF_SRC := src/drivers/sound/sof/sof.c
EXTRA_system/dsp := $(SOF_SRC)
EXTRA_apps/rec := $(SOF_SRC)
build/bin/apps/rec.efi: $(SOF_SRC) src/drivers/sound/sof/sof.h
# micd keeps the mics recording in the background: a UEFI driver that stays loaded, like voiced
build/bin/system/micd.efi: src/bin/system/micd.c $(SOF_SRC) src/drivers/sound/sof/sof.h $(LIB)
	@mkdir -p build/bin/system
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_boot_service_driver -o $@ $< $(SOF_SRC) src/lib.c src/keys.c src/math.c src/gfx.c
# chatd keeps chat (src/bin/apps/chat.c, built again) loaded on the CPU for hey paddy: a driver too
build/bin/system/chatd.efi: src/bin/system/chatd.c src/bin/apps/chat.c src/voice/settings.h $(LIB)
	@mkdir -p build/bin/system
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_boot_service_driver -o $@ $< src/lib.c src/keys.c src/math.c src/gfx.c
# whisperd keeps whisper (src/bin/apps/whisper.c, built again) loaded for hey paddy: a driver too
build/bin/system/whisperd.efi: src/bin/system/whisperd.c src/bin/apps/whisper.c $(LIB)
	@mkdir -p build/bin/system
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_boot_service_driver -o $@ $< src/lib.c src/keys.c src/math.c src/gfx.c
build/bin/system/dsp.efi: $(SOF_SRC) src/drivers/sound/sof/sof.h
# Third-party C (minimp3, shine, stb_image) is built against src/clib's few headers, with
# src/clib/clib.c for what lib.c lacks (memory that knows its size, strlen ...).
CLIB_OBJ := build/clib/clib.o
CLIB_CFLAGS := $(filter-out -Wall -Wextra,$(CFLAGS)) -w -Isrc/clib
build/clib/clib.o: src/clib/clib.c $(wildcard src/clib/*.h)
	@mkdir -p build/clib
	$(CC) $(CLIB_CFLAGS) -c -o $@ $<
# mp3 (src/mp3): minimp3 decodes, shine encodes, if make fetch has them; shine's AVX2 file isn't
# built (see mp3.c). Programs that use mp3 get -DMP3; without it they say mp3 isn't built in.
MP3_LIBS := $(and $(wildcard third_party/minimp3/minimp3.h),$(wildcard third_party/shine/src/lib/shine.h))
SHINE_SRC := $(filter-out %/kernels_x86.c,$(wildcard third_party/shine/src/lib/*.c))
MP3_OBJ := build/mp3/mp3.o $(patsubst third_party/shine/src/lib/%.c,build/mp3/shine-%.o,$(SHINE_SRC)) $(CLIB_OBJ)
MP3_CFLAGS := $(CLIB_CFLAGS) -DSHINE_NO_ENVIRONMENT -Ithird_party/minimp3 -Ithird_party/shine/src/lib
build/mp3/mp3.o: src/mp3/mp3.c src/mp3/mp3.h third_party/minimp3/minimp3.h
	@mkdir -p build/mp3
	$(CC) $(MP3_CFLAGS) -c -o $@ $<
build/mp3/shine-%.o: third_party/shine/src/lib/%.c
	@mkdir -p build/mp3
	$(CC) $(MP3_CFLAGS) -c -o $@ $<
ifneq ($(MP3_LIBS),)
MP3_PROGS := apps/listen apps/whisper apps/rec
$(foreach p,$(MP3_PROGS),$(eval EXTRA_$(p) += $(MP3_OBJ)))
$(foreach p,$(MP3_PROGS),$(eval CFLAGS_$(p) += -DMP3))
$(foreach p,$(MP3_PROGS),$(eval build/bin/$(p).efi: $(MP3_OBJ) src/mp3/mp3.h))
endif
# Pictures (src/image): stb_image reads them (JPEG, PNG, GIF, BMP ...), stb_image_write saves
# PNGs, if make fetch has them (public domain). view and paint get -DPICTURES.
IMAGE_LIBS := $(and $(wildcard third_party/stb/stb_image.h),$(wildcard third_party/stb/stb_image_write.h))
# WebP too when make fetch has simplewebp (BSD).
IMAGE_OBJ := build/image/image.o $(CLIB_OBJ)
WEBP_FLAGS := $(if $(wildcard third_party/simplewebp/simplewebp.h),-DWEBP -Ithird_party/simplewebp)
build/image/image.o: src/image/image.c src/image/image.h $(wildcard third_party/stb/*.h third_party/simplewebp/*.h)
	@mkdir -p build/image
	$(CC) $(CLIB_CFLAGS) -Ithird_party/stb $(WEBP_FLAGS) -c -o $@ $<
ifneq ($(IMAGE_LIBS),)
IMAGE_PROGS := apps/view apps/paint apps/wiki
$(foreach p,$(IMAGE_PROGS),$(eval EXTRA_$(p) += $(IMAGE_OBJ)))
$(foreach p,$(IMAGE_PROGS),$(eval CFLAGS_$(p) += -DPICTURES))
$(foreach p,$(IMAGE_PROGS),$(eval build/bin/$(p).efi: $(IMAGE_OBJ) src/image/image.h))
endif
# wiki: Kiwix .zim files (src/wiki/zim.c); their clusters are zstd, unpacked by zstd's
# educational decoder (third_party/zstd, BSD) when make fetch has it.
EXTRA_apps/wiki += src/wiki/zim.c
build/bin/apps/wiki.efi: src/wiki/zim.c src/wiki/zim.h
ifneq ($(wildcard third_party/zstd/zstd_decompress.c),)
EXTRA_apps/wiki := $(filter-out $(CLIB_OBJ),$(EXTRA_apps/wiki)) build/wiki/zstd.o $(CLIB_OBJ)
CFLAGS_apps/wiki += -DZSTD
build/bin/apps/wiki.efi: build/wiki/zstd.o
build/wiki/zstd.o: src/wiki/zstd.c third_party/zstd/zstd_decompress.c third_party/zstd/zstd_decompress.h
	@mkdir -p build/wiki
	$(CC) $(CLIB_CFLAGS) -Ithird_party/zstd -c -o $@ $<
endif

# gbc: the Game Boy (src/gbc), and its test ROMs run on the Mac (make gbc-test)
GBC_SRC := src/gbc/gb.c src/gbc/cpu.c src/gbc/ppu.c src/gbc/apu.c
EXTRA_games/gbc := $(GBC_SRC)
build/bin/games/gbc.efi: $(GBC_SRC) src/gbc/gb.h
# mine.c includes its parts from src/mine
build/bin/games/mine.efi: $(wildcard src/mine/*.c)
build/bin/%.efi: src/bin/%.c $(LIB)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CFLAGS_$*) $(APP_LDFLAGS) -o $@ $< $(EXTRA_$*) src/lib.c src/keys.c src/math.c src/gfx.c

build/man/%: man/%
	@mkdir -p $(dir $@)
	cp $< $@

# BooterLoad and the GSP's bootloader, from NVIDIA's open source (MIT), in one file
nvidia/boot-ga10x.bin: tools/nvidia_boot.py $(wildcard nvidia/open/*.c)
	python3 tools/nvidia_boot.py nvidia/open $@

# Copies TryonOS onto a FAT32 disk mounted at $(1): the OS, /bin, /man, the examples and
# any models in models/. Files you made in /home are kept. Models are copied when new or
# changed; FAT32 can't hold files over 4 GB, so big ones are split into 1 GB parts
# (name.gguf.000, .001 ...) that chat reads back as one.
# ---- tcc (src/tcc): TinyCC, compiling and running C on TryonOS. /bin/tcc/ on the stick holds
# tcc.efi, the headers C programs include, and TinyCC's licence. TinyCC's source comes from
# make fetch; without it there's no tcc.
TCC_HDRS := $(wildcard src/tcc/include/*.h src/tcc/include/sys/*.h)
# TinyCC, built to make x86-64 PE code like ours (src/tcc/host.h), with our C library's headers
build/tcc/libtcc.o: $(wildcard $(TINYCC)/*.c $(TINYCC)/*.h) src/tcc/host.h src/tcc/config.h $(TCC_HDRS)
	@mkdir -p build/tcc
	$(CC) $(CFLAGS) -nostdlibinc -U_WIN32 -U_WIN64 -U_MSC_VER -include src/tcc/host.h -Isrc/tcc \
	  -Isrc/tcc/include -w -c -o $@ $(TINYCC)/libtcc.c
# TryonOS's library, with its malloc and free renamed so the C library's can take their names
build/tcc/lib.o: $(LIB) src/tcc/libc.c
	@mkdir -p build/tcc
	$(CC) $(CFLAGS) -Dmalloc=lib_malloc -Dfree=lib_free -c -o build/tcc/lib.o src/lib.c
	$(CC) $(CFLAGS) -Dmalloc=lib_malloc -Dfree=lib_free -c -o build/tcc/keys.o src/keys.c
	$(CC) $(CFLAGS) -Dmalloc=lib_malloc -Dfree=lib_free -c -o build/tcc/math.o src/math.c
	$(CC) $(CFLAGS) -Dmalloc=lib_malloc -Dfree=lib_free -c -o build/tcc/gfx.o src/gfx.c
	$(CC) $(CFLAGS) -fno-builtin -Wno-incompatible-library-redeclaration -Dmalloc=lib_malloc \
	  -Dfree=lib_free -c -o build/tcc/libc.o src/tcc/libc.c
build/bin/tcc/tcc.efi: build/tcc/libtcc.o build/tcc/lib.o build/bin/tcc/lib/tryonos.a src/tcc/main.c src/tcc/symbols.c $(TCC_HDRS) $(TINYCC)/COPYING src/tcc/README.txt
	@mkdir -p build/bin/tcc/include/sys
	$(CC) $(CFLAGS) $(LDFLAGS) -fno-builtin -Wno-incompatible-library-redeclaration -o $@ \
	  src/tcc/main.c src/tcc/symbols.c build/tcc/libtcc.o build/tcc/lib.o build/tcc/math.o \
	  build/tcc/gfx.o build/tcc/keys.o build/tcc/libc.o
	cp $(TINYCC)/include/*.h src/tcc/include/*.h build/bin/tcc/include/
	cp src/tcc/include/sys/*.h build/bin/tcc/include/sys/
	cp $(TINYCC)/COPYING build/bin/tcc/LICENSE.txt
	cp src/tcc/README.txt build/bin/tcc/README.txt

# The library tcc -o links into the .efi programs it makes (/bin/tcc/lib): the C library and
# TryonOS's own, compiled by TinyCC itself (so they're in its object format), with TinyCC
# built for this Mac (cross). start.o is where those programs begin.
AR        := $(shell brew --prefix llvm)/bin/llvm-ar
CROSS     := build/tcc/cross
TCC_LIBSRC := src/tcc/libc.c src/lib.c src/keys.c src/math.c src/gfx.c
$(CROSS): src/tcc/cross.c $(wildcard $(TINYCC)/*.c $(TINYCC)/*.h) src/tcc/config.h
	@mkdir -p build/tcc
	cc -O1 -w -DTCC_TARGET_PE -DTCC_TARGET_X86_64 -DONE_SOURCE=1 -DCONFIG_TCC_STATIC -Isrc/tcc -o $@ src/tcc/cross.c $(TINYCC)/libtcc.c
# (split renamed too: a common name in C programs, awk's for one)
TCC_XFLAGS := -Isrc/tcc/include -I$(TINYCC)/include -Dmalloc=lib_malloc -Dfree=lib_free -Dsplit=lib_split
build/bin/tcc/lib/tryonos.a: $(CROSS) $(TCC_LIBSRC) src/tcc/start.c $(LIB) $(TCC_HDRS)
	@mkdir -p build/bin/tcc/lib
	for f in $(TCC_LIBSRC); do $(CROSS) $(TCC_XFLAGS) -c $$f -o build/tcc/$$(basename $$f .c).to || exit 1; done
	$(CROSS) $(TCC_XFLAGS) -c src/tcc/start.c -o build/bin/tcc/lib/start.o
	rm -f $@
	$(AR) --format=gnu rcs $@ $(patsubst %.c,build/tcc/%.to,$(notdir $(TCC_LIBSRC)))

# Lua: every file but luac.c, each with src/lua/config.h first (TryonOS isn't Windows)
LUA_SRC := $(filter-out %/luac.c,$(wildcard $(LUA_DIR)/src/*.c)) src/lua/about.c
LUA_OBJ := $(patsubst %.c,build/lua/%.o,$(notdir $(LUA_SRC)))
build/lua/%.o: $(LUA_DIR)/src/%.c src/lua/config.h $(CROSS) $(TCC_HDRS)
	@mkdir -p build/lua
	$(CROSS) -include src/lua/config.h -Isrc/tcc/include -I$(TINYCC)/include -c $< -o $@
build/lua/about.o: src/lua/about.c $(CROSS)
	@mkdir -p build/lua
	$(CROSS) -c $< -o $@
build/bin/lua.efi: $(LUA_OBJ) build/bin/tcc/lib/tryonos.a
	$(CROSS) $(LUA_OBJ) build/bin/tcc/lib/start.o build/bin/tcc/lib/tryonos.a -o $@

# awk: its grammar through bison, and the table of what runs each token (tools/awk_proctab.py,
# which does what awk's maketab does)
AWK_OBJ := $(patsubst %,build/awk/%.o,b lex lib main parse run tran awkgram.tab proctab about)
build/awk/awkgram.tab.c build/awk/awkgram.tab.h: $(AWK_DIR)/awkgram.y
	@mkdir -p build/awk
	bison -d -o build/awk/awkgram.tab.c $< 2>/dev/null
build/awk/proctab.c: build/awk/awkgram.tab.h $(AWK_DIR)/maketab.c tools/awk_proctab.py
	python3 -I tools/awk_proctab.py $(AWK_DIR)/maketab.c build/awk/awkgram.tab.h > $@
AWK_CC = $(CROSS) -I$(AWK_DIR) -Ibuild/awk -Isrc/tcc/include -I$(TINYCC)/include -w
build/awk/%.o: $(AWK_DIR)/%.c build/awk/awkgram.tab.h $(CROSS) $(TCC_HDRS)
	$(AWK_CC) -c $< -o $@
build/awk/%.o: build/awk/%.c $(CROSS) $(TCC_HDRS)
	$(AWK_CC) -c $< -o $@
build/awk/about.o: src/awk/about.c $(CROSS)
	@mkdir -p build/awk
	$(CROSS) -c $< -o $@
build/bin/awk.efi: $(AWK_OBJ) build/bin/tcc/lib/tryonos.a
	$(CROSS) $(AWK_OBJ) build/bin/tcc/lib/start.o build/bin/tcc/lib/tryonos.a -o $@

define install
	@case "$(1)" in ""|/) echo "install: no disk folder given"; exit 1;; esac
	@# Older images used BIN and HOME in capitals: rename them (FAT ignores case, so via a temp name)
	@cd "$(1)" && for d in BIN HOME MAN; do \
	  if ls | grep -qx $$d; then l=$$(echo $$d | tr A-Z a-z); mv $$d $$l.tmp && mv $$l.tmp $$l; fi; done
	mkdir -p "$(1)/bin" "$(1)/man" "$(1)/home/examples" "$(1)/home/roms"
	@# What PCs boot: on this volume, or (an exFAT stick) on its FAT32 boot partition, $(3)
	mkdir -p "$(or $(3),$(1))/EFI/BOOT" && cp -X $(OS) "$(or $(3),$(1))/EFI/BOOT/"
	@# Older sticks had every program in /bin, and copies for second names: remove those, or
	@# an old copy in /bin would run instead of the new one in its folder
	@cd "$(1)/bin" && rm -f nano.efi edit.efi rm.efi dir.efi cls.efi less.efi type.efi rename.efi ren.efi calendar.efi hello.efi \
	  $(notdir $(filter build/bin/apps/% build/bin/system/% build/bin/games/%,$(PROGS)))
	@cd "$(1)/man" && rm -f nano.txt edit.txt rm.txt dir.txt cls.txt less.txt type.txt rename.txt ren.txt calendar.txt
	cp -X build/bin/*.efi "$(1)/bin/"
	for d in apps system games; do mkdir -p "$(1)/bin/$$d" && cp -X build/bin/$$d/*.efi "$(1)/bin/$$d/"; done
	@if [ -f build/bin/tcc/tcc.efi ]; then mkdir -p "$(1)/bin/tcc" && cp -RX build/bin/tcc/ "$(1)/bin/tcc/"; fi
	cp -X build/man/*.txt "$(1)/man/"
	mkdir -p "$(1)/bin/apps/say-credits"
	cp -X third_party/pocket-tts/LICENSE "$(1)/bin/apps/say-credits/LICENSE.txt"
	cp -X third_party/pocket-tts/TRYONOS.md "$(1)/bin/apps/say-credits/PORT.md"
	cp -X docs/voice.md "$(1)/bin/apps/say-credits/README.md"
	@# Licences of downloaded code built into programs (BSD and MIT want their text kept with them)
	mkdir -p "$(1)/man/licences"
	@if [ -f third_party/zstd/LICENSE ]; then cp -X third_party/zstd/LICENSE "$(1)/man/licences/zstd.txt"; fi
	@if [ -f third_party/simplewebp/LICENSE.md ]; then cp -X third_party/simplewebp/LICENSE.md "$(1)/man/licences/simplewebp.txt" && cp -X third_party/simplewebp/PATENTS.md "$(1)/man/licences/simplewebp-patents.txt"; fi
	@if [ -f third_party/stb/LICENSE ]; then cp -X third_party/stb/LICENSE "$(1)/man/licences/stb.txt"; fi
	cp -RX examples/ "$(1)/home/examples/"
	rm -rf "$(1)/home/examples/native"    # built on the Mac with clang (needs src/lib.h): not for tcc
	@# Models: in /data/models on an exFAT stick ($(2) is its /data), whole; on a FAT32 one in
	@# /models, in 1 GB parts when over 4 GB. TryonOS finds them as /models either way.
	@mkdir -p "$(if $(2),$(2)/models,$(1)/models)"
	@if [ -d models/pocket-tts ]; then mkdir -p "$(if $(2),$(2)/models,$(1)/models)/pocket-tts" && cp -RX models/pocket-tts/ "$(if $(2),$(2)/models,$(1)/models)/pocket-tts/"; fi
	@if [ -d bible ]; then mkdir -p "$(1)/bible" && cp -X bible/*.txt "$(1)/bible/"; fi
	@if [ -f build/dict/words.txt ]; then mkdir -p "$(1)/dict" && cp -X build/dict/*.txt "$(1)/dict/"; fi
	@if [ -d tests/corpus ]; then mkdir -p "$(1)/home/games" && cp -X tests/corpus/* "$(1)/home/games/"; fi
	@for f in models/*.gguf models/ggml-*.bin; do [ -f "$$f" ] || continue; b=$$(basename "$$f"); \
	  size=$$(stat -f%z "$$f"); \
	  have=$$(stat -f%z "$(if $(2),$(2)/models,$(1)/models)/$$b" 2>/dev/null || echo 0); [ -f "$(if $(2),$(2)/models,$(1)/models)/$$b.000" ] && have=$$size; \
	  room=$$(df -k "$(if $(2),$(2)/models,$(1)/models)" | awk 'NR==2 {print $$4 * 1024}'); \
	  if [ $$have -ne $$size ] && [ $$size -gt $$room ]; then echo "skipping $$b: not enough room on $(1)"; continue; fi; \
	  if [ $$size -lt 4000000000 ] || [ -n "$(2)" ]; then \
	    [ "$$(stat -f%z "$(if $(2),$(2)/models,$(1)/models)/$$b" 2>/dev/null)" = "$$size" ] || { echo "copying $$b"; cp -X "$$f" "$(if $(2),$(2)/models,$(1)/models)/"; }; \
	  else \
	    [ -f "$(if $(2),$(2)/models,$(1)/models)/$$b.000" ] || { echo "splitting $$b into 1 GB parts"; split -b 1000m -a 3 -d "$$f" "$(if $(2),$(2)/models,$(1)/models)/$$b."; }; \
	  fi; done
	@# NVIDIA's GPU firmware, if it's on this Mac (nvidia/, private: see nvidia/README.txt)
	@if [ "$(NVIDIA)" = 1 ] && [ -f nvidia/firmware/gsp_ga10x.bin ] && [ -f nvidia/boot-ga10x.bin ]; then mkdir -p "$(1)/nvidia"; \
	  for f in nvidia/firmware/gsp_ga10x.bin nvidia/boot-ga10x.bin; do \
	    cmp -s "$$f" "$(1)/nvidia/$$(basename $$f)" || { echo "copying $$f"; cp -X "$$f" "$(1)/nvidia/"; }; done; fi
	@# Intel's audio DSP firmware (sof/, from make fetch) for dsp, with its licence
	@if [ "$(HDA)" = 1 ] && [ -f sof/sof-adl.ri ]; then mkdir -p "$(1)/sof"; \
	  for f in sof/sof-adl.ri sof/sof-hda-generic-2ch.tplg sof/LICENCE.txt; do \
	    cmp -s "$$f" "$(1)/$$f" || { echo "copying $$f"; cp -X "$$f" "$(1)/sof/"; }; done; fi
	@# macOS leaves ._name files beside copies on FAT disks; TryonOS would list them
	@# (skipping macOS's own folders there, like .Spotlight-V100, which it won't let us read)
	find "$(1)/" $(3) \( -name '.Spotlight-V100' -o -name '.fseventsd' -o -name '.Trashes' \) -prune -o -type f -name '._*' -exec rm -f {} +
endef

# A FAT32 disk image ($(IMG_SIZE)) that acts like the USB stick, for testing in QEMU.
# It is made once; after that `make image` only updates it, so the files you make in
# /home are kept. `make clean` throws it away. (Edits in /home/examples are overwritten.)
image: all $(wildcard nvidia/boot-ga10x.bin)
	@if pgrep -f '[q]emu-system.*file=$(IMG)' >/dev/null; then echo 'QEMU is using $(IMG): close it first, then run make again.'; exit 1; fi
	@if [ ! -f $(IMG) ]; then \
	  hdiutil create -quiet -size $(IMG_SIZE) -fs "MS-DOS FAT32" -volname TRYONOS -layout MBRSPUD build/usb.dmg && \
	  mv build/usb.dmg $(IMG); fi
	@mkdir -p $(MNT)
	hdiutil attach -quiet -imagekey diskimage-class=CRawDiskImage -mountpoint $(MNT) $(IMG)
	$(call install,$(MNT))
	hdiutil detach -quiet $(MNT)
	$(call install_bios,$(IMG))

# A real USB stick, formatted FAT32 (in Disk Utility: "MS-DOS (FAT)", scheme "Master Boot
# Record" or "GUID"), or laid out by make usb-format (exFAT, with a FAT32 boot partition: the
# boot file goes there, everything else on the exFAT one, models in /data/models).
# Plug it in, then: make usb USB=/Volumes/<its name>
USB_EXFAT = $(shell diskutil info "$(USB)" 2>/dev/null | grep -q 'Personality: *ExFAT' && echo yes)
USB_BOOT = $(shell d=$$(diskutil info "$(USB)" 2>/dev/null | sed -n 's/.*Part of Whole: *//p'); \
  [ -n "$$d" ] && diskutil info "$${d}s1" 2>/dev/null | grep -q 'Personality: *MS-DOS FAT32' && \
  diskutil info "$${d}s1" | sed -n 's/.*Mount Point: *//p')
usb: all $(wildcard nvidia/boot-ga10x.bin)
	@case "$(USB)" in /Volumes/?*) ;; *) echo 'Usage: make usb USB=/Volumes/<your USB stick>'; exit 1;; esac
	@[ -d "$(USB)" ] || { echo "$(USB) is not plugged in"; exit 1; }
	@[ -z "$(USB_EXFAT)" ] || [ -n "$(USB_BOOT)" ] || { echo "$(USB) is exFAT, but its disk has no FAT32 boot partition mounted (make usb-format makes both)"; exit 1; }
	$(call install,$(USB),$(if $(USB_EXFAT),$(USB)/data),$(if $(USB_EXFAT),$(USB_BOOT)))
	@sync; diskutil eject "$(USB)" >/dev/null && echo "Done, and ejected: unplug the stick, plug it into the PC and boot from it (F12 on most laptops)." \
	  || echo "Done, but macOS couldn't eject $(USB) (a window or program using it?): eject it in Finder before unplugging."
	@echo "(For PCs with a BIOS instead of UEFI, also: make usb-bios DISK=/dev/diskN)"

# ERASES a stick and makes it a small FAT32 "BOOT" partition (what PCs boot from; FAT=256M
# unless given) + exFAT "TRYONOS" with everything else (no 4 GB limit). Then make usb
# USB=/Volumes/TRYONOS (it finds BOOT itself) and make usb-bios. See tools/usb_format.sh.
usb-format:
	@sh tools/usb_format.sh "$(DISK)" "$(FAT)"

# The same stick, made to boot on BIOS PCs too (see tools/usb_bios.sh; it checks a lot first).
usb-bios: $(BIOS)
	@sh tools/usb_bios.sh "$(DISK)"

# Run in a window (full screen; Cmd+F to leave full screen, Ctrl+Option+G frees the mouse).
# Sound comes out of the Mac: the PC speaker, and an Intel HD Audio card (what HDA=1 builds
# drive: say, bible's reading aloud, listen, gbc), both through the same output.
QEMU_SOUND := -audiodev coreaudio,id=snd -machine pcspk-audiodev=snd -device intel-hda -device hda-output,audiodev=snd
run: image
	qemu-system-x86_64 -m $(MEM) $(QEMU_FAST) $(QEMU_KEYS) -net none -display cocoa,zoom-to-fit=on,full-screen=on \
	  $(QEMU_SOUND) \
	  -drive if=pflash,format=raw,readonly=on,file=$(OVMF) \
	  -drive format=raw,file=$(IMG)

# The same disk on a PC with a BIOS instead of UEFI (QEMU's own firmware, SeaBIOS, is a BIOS).
run-bios: image
	qemu-system-x86_64 -m $(MEM) $(QEMU_FAST) $(QEMU_KEYS) -net none -display cocoa,zoom-to-fit=on \
	  $(QEMU_SOUND) \
	  -drive format=raw,file=$(IMG)

# chat built as an ordinary program for this Mac, for fast testing (see tests/host.c).
host: build/host/chat
build/host/chat: src/bin/apps/chat.c src/math.c tests/host.c src/lib.h
	@mkdir -p build/host build/hostroot/home
	@ln -sfn ../../models build/hostroot/models
	@ln -sfn ../bin build/hostroot/bin
	cc -O2 -w -o $@ src/bin/apps/chat.c src/math.c tests/host.c

# whisper the same way: make host-whisper, then build/host/whisper -m tiny.en file.wav
host-whisper: build/host/whisper
build/host/whisper: src/bin/apps/whisper.c src/math.c tests/host.c src/lib.h
	@mkdir -p build/host build/hostroot/home
	@ln -sfn ../../models build/hostroot/models
	cc -O2 -w -o $@ src/bin/apps/whisper.c src/math.c tests/host.c

# Downloads what isn't kept in git (TinyCC, llm.asm, the Bibles, NVIDIA's and Intel's firmware,
# the chat, whisper and say models),
# asking before each one. See tools/fetch.sh.
fetch:
	@tools/fetch.sh

# The diary's cryptography checked on this Mac against hashlib, RFC/FIPS test vectors and OpenSSL.
crypto-test: src/crypto.c src/crypto.h tests/crypto_test.c tests/crypto_test.py
	@mkdir -p build
	cc -O2 -Wall -o build/crypto_test tests/crypto_test.c src/crypto.c
	python3 tests/crypto_test.py

clean:
	rm -rf build

.PHONY: all image usb usb-format usb-bios run run-bios clean host crypto-test fetch

# Hardware-independent keyboard parser, held-state and cleanup tests.
keys-test: tests/keys_test.c src/keys.c src/lib.h src/efi.h
	@mkdir -p build
	cc -std=c11 -O1 -fno-builtin -Wall -Wextra tests/keys_test.c -o build/keys_test
	build/keys_test

.PHONY: keys-test

# exFAT (src/exfat.c, /data) against disk images macOS's own exFAT writes.
exfat-test: tests/exfat_test.c tests/exfat_test.py src/exfat.c src/efi.h
	@mkdir -p build
	cc -std=c11 -O2 -fno-builtin -Wall -Wextra tests/exfat_test.c -o build/exfat_test
	python3 tests/exfat_test.py

.PHONY: exfat-test

# gbc's emulator (src/gbc) on the Mac with test ROMs (make fetch: "Game Boy test ROMs"): the
# CPU and timing tests must say Passed, the acid2 pictures must match their references.
GBC_ROMS := tests/gbc-roms
gbc-test: $(GBC_SRC) src/gbc/gb.h tests/gbc_test.c tests/gbc_compare.py
	@test -f $(GBC_ROMS)/cpu_instrs.gb || { echo "gbc-test: no test ROMs: make fetch (Game Boy test ROMs)"; exit 1; }
	@mkdir -p build/gbc
	cc -O2 -Wall -Wextra -o build/gbc/gbc_test tests/gbc_test.c $(GBC_SRC)
	@for t in cpu_instrs instr_timing mem_timing; do \
	  printf '%-14s ' $$t; build/gbc/gbc_test $(GBC_ROMS)/$$t.gb 4000 | grep -q Passed && echo passed || { echo FAILED; exit 1; }; done
	@for t in dmg-acid2.gb cgb-acid2.gbc; do \
	  build/gbc/gbc_test $(GBC_ROMS)/$$t 120 build/gbc/$$t.ppm >/dev/null; \
	  printf '%-14s ' $${t%.*}; python3 -I tests/gbc_compare.py $(GBC_ROMS)/$${t%.*}.png build/gbc/$$t.ppm || exit 1; done

.PHONY: gbc-test

# Instrumented graphical regression build; diagnostic output goes only to QEMU port 0xe9.
keys-graphics-build:
	@mkdir -p build/keys-graphics
	$(CC) $(CFLAGS) -DKEYBOARD_QEMU_TEST $(LDFLAGS) -o build/keys-graphics/BOOTX64.EFI src/os.c src/con.c src/tasks.c src/lib.c src/keys.c src/math.c
	$(CC) $(CFLAGS) -DKEYBOARD_QEMU_TEST $(LDFLAGS) -o build/keys-graphics/keytest.efi src/bin/system/keytest.c src/lib.c src/keys.c src/math.c src/gfx.c
	$(CC) $(CFLAGS) -DKEYBOARD_QEMU_TEST $(LDFLAGS) -o build/keys-graphics/leap.efi src/bin/games/leap.c src/lib.c src/keys.c src/math.c src/gfx.c

.PHONY: keys-graphics-build

build/bin/apps/chat.efi: src/voice/settings.h

# Neural speech: pinned Pocket TTS C port, with the existing freestanding libc.
VOICE_SRC := ptts ptts_audio ptts_safetensors ptts_spm ptts_kernels ptts_flowlm ptts_mimi
VOICE_OBJ := $(addprefix build/voice/,$(addsuffix .o,$(VOICE_SRC))) build/voice/fast.o
build/voice/fast.o: src/voice/fast.c src/voice/fast_body.h
	@mkdir -p build/voice
	$(CC) $(CFLAGS) -O2 -c $< -o $@
build/voice/%.o: third_party/pocket-tts/%.c src/voice/compat.h
	@mkdir -p build/voice
	$(CC) $(CFLAGS) -DTRYONOS_VOICE -U_WIN32 -U_WIN64 -U_MSC_VER -Isrc/tcc/include -include src/voice/compat.h -c $< -o $@
build/bin/apps/say.efi: build/bin/apps/%.efi: src/bin/apps/%.c $(VOICE_OBJ) build/tcc/lib.o src/voice/voice.c src/voice/voice.h src/voice/settings.h
	@mkdir -p build/bin/apps
	$(CC) $(CFLAGS) $(LDFLAGS) -Dmalloc=lib_malloc -Dfree=lib_free -o $@ $< src/voice/voice.c $(VOICE_OBJ) build/tcc/lib.o build/tcc/keys.o build/tcc/math.o build/tcc/gfx.o build/tcc/libc.o

# voiced: the same engine as a UEFI driver that stays loaded (started at boot)
build/bin/system/voiced.efi: src/bin/system/voiced.c $(VOICE_OBJ) build/tcc/lib.o src/voice/voice.c src/voice/voice.h src/voice/settings.h
	@mkdir -p build/bin/system
	$(CC) $(CFLAGS) -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_boot_service_driver -Dmalloc=lib_malloc -Dfree=lib_free -o $@ $< src/voice/voice.c $(VOICE_OBJ) build/tcc/lib.o build/tcc/keys.o build/tcc/math.o build/tcc/gfx.o build/tcc/libc.o

# Just the say voice (make fetch offers it too). No downloads during a normal build.
.PHONY: fetch-voice
fetch-voice:
	python3 tools/fetch_voice.py
