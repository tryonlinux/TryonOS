#!/bin/bash
# make fetch: downloads what TryonOS uses but doesn't keep in its git repo, each from where it
# officially comes from, pinned to one exact version. Every file is checked against
# tools/fetch.sha256 (the bytes TryonOS was tested with) and refused if it's different.
# It asks before each download, and skips what's already here and correct.
#
#   TinyCC 0.9.27        third_party/tinycc/   the C compiler (LGPL), from savannah.gnu.org
#   Lua 5.4.9            third_party/lua/      the Lua language (MIT), from lua.org
#   awk                  third_party/awk/      the One True AWK (Aho, Weinberger, Kernighan; Lucent's
#                                          permissive licence), from FreeBSD's copy
#   llm.asm              third_party/llm.asm/      gpuchat's GPU code (MIT), github.com/alesha-pro/llm.asm
#   minimp3              third_party/minimp3/  the mp3 decoder (CC0), github.com/lieff/minimp3
#   shine                third_party/shine/    the mp3 encoder (LGPL 2), github.com/toots/shine
#   stb_image            third_party/stb/      pictures for view and paint (public domain or MIT),
#                                          github.com/nothings/stb
#   simplewebp           third_party/simplewebp/  WebP pictures (Wikipedia's) for view, paint and wiki
#                                          (BSD), github.com/MikuAuahDark/simplewebp
#   zstd decoder         third_party/zstd/     unpacks Kiwix .zim files for wiki (BSD), zstd's
#                                          educational decoder, github.com/facebook/zstd
#   SCOWL en_US          third_party/scowl/    the spelling dictionary for tvim and diary (SCOWL's
#                                          permissive licence), github.com/en-wl/wordlist
#   Bibles               bible/            KJV, ASV, Douay-Rheims (public domain), from
#                                          github.com/scrollmapper/bible_databases, converted
#                                          by tools/bible_convert.py
#   NVIDIA firmware      nvidia/           for gpu and gpuchat: NVIDIA's GSP firmware, from their
#                                          Linux driver 610.43.02 (NVIDIA's licence: personal use;
#                                          never commit or share it), and two boot programs
#                                          from their open-source driver (MIT)
#   Super Star Trek      examples/classic/ the 1978 BASIC game (Mayfield, Leedom; from David Ahl's
#                                          BASIC Computer Games), from coding-horror/basic-computer-games
#   Game Boy tests       tests/gbc-roms/   for make gbc-test: Blargg's and Matt Currie's test ROMs
#   Intel DSP firmware   sof/              Sound Open Firmware for Alder Lake (Intel-signed, BSD), for
#                                          the ThinkPad's digital mics, from github.com/thesofproject/sof-bin
#   Qwen3 models         models/          0.6B, 4B (Q4_K_M), 8B (Q8_0), from huggingface.co/Qwen
#   Say voice            models/pocket-tts/  Kyutai's Pocket TTS and its eight voices (tools/fetch_voice.py)
#   Whisper models       models/          tiny.en (hey paddy's), base.en, small.en, medium.en, large-v3
#                                          (OpenAI's, MIT), from huggingface.co/ggerganov/whisper.cpp
#
# Needs: curl, shasum, tar, python3; zstd for the NVIDIA firmware (brew install zstd).
set -u
cd "$(dirname "$0")/.." || exit 1
SUMS=tools/fetch.sha256
TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT

TCC_URL=https://download.savannah.gnu.org/releases/tinycc/tcc-0.9.27.tar.bz2
LUA_URL=https://www.lua.org/ftp/lua-5.4.9.tar.gz
AWK_COMMIT=b45a181a74c816cfc553e8210954916887fb94dc
AWK_URL=https://raw.githubusercontent.com/freebsd/freebsd-src/$AWK_COMMIT/contrib/one-true-awk
LLM_COMMIT=4329d9dd47dbe6484dba1863e0409ae3583f8409
LLM_URL=https://codeload.github.com/alesha-pro/llm.asm/tar.gz/$LLM_COMMIT
BIBLE_COMMIT=d15df503c89c10537166df5bac530abbb43d7749
BIBLE_URL=https://raw.githubusercontent.com/scrollmapper/bible_databases/$BIBLE_COMMIT/formats/txt
NV_VERSION=610.43.02
NV_URL=https://download.nvidia.com/XFree86/Linux-x86_64/$NV_VERSION/NVIDIA-Linux-x86_64-$NV_VERSION-no-compat32.run
NV_OPEN_URL=https://raw.githubusercontent.com/NVIDIA/open-gpu-kernel-modules/$NV_VERSION
HF=https://huggingface.co
MINIMP3_COMMIT=d48cd4c46b56e03a5a06449506f0ef05abd98b19
MINIMP3_URL=https://raw.githubusercontent.com/lieff/minimp3/$MINIMP3_COMMIT
SHINE_COMMIT=85b0578207e21fc2c35ee4b7128573d3eec98ada
SHINE_URL=https://codeload.github.com/toots/shine/tar.gz/$SHINE_COMMIT
STB_COMMIT=21866938dc8288aec83f31bb02e655a0d3847cd7
STB_URL=https://raw.githubusercontent.com/nothings/stb/$STB_COMMIT
WEBP_COMMIT=749fea4390dff4fcc5dec7dcae8cb7a8da95d63a
WEBP_URL=https://raw.githubusercontent.com/MikuAuahDark/simplewebp/$WEBP_COMMIT
ZSTD_COMMIT=f8745da6ff1ad1e7bab384bd1f9d742439278e99
ZSTD_URL=https://raw.githubusercontent.com/facebook/zstd/$ZSTD_COMMIT
SCOWL_REL=2026.02.25
SCOWL_URL=https://github.com/en-wl/wordlist/releases/download/rel-$SCOWL_REL/hunspell-en_US-$SCOWL_REL.zip
SST_COMMIT=31c856d86720e85473ce502d006ad5feee6e180b
SST_URL=https://raw.githubusercontent.com/coding-horror/basic-computer-games/$SST_COMMIT/84_Super_Star_Trek/superstartrek.bas

# ---------------------------------------------------------------- helpers
# Is every file listed in fetch.sha256 under this path here and correct?
have() { grep -q "  $1" "$SUMS" && grep "  $1" "$SUMS" | shasum -a 256 -c --status 2>/dev/null; }
# Check the files under this path; on a mismatch, say which and remove them all.
verify() {
    local bad
    bad=$(grep "  $1" "$SUMS" | shasum -a 256 -c 2>/dev/null | grep -v ': OK$')
    if [ -n "$bad" ]; then
        echo "  WRONG: these don't match what TryonOS was tested with, so they were removed:"
        echo "$bad" | sed 's/^/    /'
        grep "  $1" "$SUMS" | sed 's/^[0-9a-f]*  //' | while read -r f; do rm -f "$f"; done
        return 1
    fi
    echo "  ok: checked $(grep -c "  $1" "$SUMS") file(s)"
}
ask() {   # ask "question": yes or no (default no)
    local a
    read -r -p "$1 [y/N] " a
    case "$a" in y|Y|yes|YES|Yes) return 0;; *) return 1;; esac
}
get() { curl -fL --retry 3 --progress-bar -o "$2" "$1"; }
step() {  # step name path size description...: 0 if it should be downloaded
    local name=$1 path=$2 size=$3; shift 3
    echo
    if have "$path"; then echo "$name: already here and correct ($path)"; return 1; fi
    echo "$name ($size)"
    for line in "$@"; do echo "  $line"; done
    ask "Download $name?"
}
for t in curl shasum tar python3; do
    command -v $t >/dev/null || { echo "fetch: needs $t"; exit 1; }
done
echo "This downloads what TryonOS uses but doesn't keep in git. It asks before each one."

# ---------------------------------------------------------------- TinyCC
if step "TinyCC 0.9.27" third_party/tinycc/ "about 1 MB" "the C compiler TryonOS will run (LGPL), from $TCC_URL"; then
    if get "$TCC_URL" "$TMP/tcc.tar.bz2" && tar -xjf "$TMP/tcc.tar.bz2" -C "$TMP"; then
        mkdir -p third_party/tinycc
        grep "  third_party/tinycc/" "$SUMS" | sed 's|^[0-9a-f]*  third_party/tinycc/||' | while read -r f; do
            mkdir -p "third_party/tinycc/$(dirname "$f")"; cp "$TMP/tcc-0.9.27/$f" "third_party/tinycc/$f"
        done
        verify third_party/tinycc/
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- Lua
if step "Lua 5.4.9" third_party/lua/ "about 400 KB" "the Lua language, built as /bin/lua.efi (MIT), from $LUA_URL"; then
    if get "$LUA_URL" "$TMP/lua.tar.gz" && tar -xzf "$TMP/lua.tar.gz" -C "$TMP"; then
        mkdir -p third_party/lua/src
        grep "  third_party/lua/" "$SUMS" | sed 's|^[0-9a-f]*  third_party/lua/||' | while read -r f; do
            cp "$TMP/lua-5.4.9/$f" "third_party/lua/$f"
        done
        verify third_party/lua/
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- awk
if step "awk" third_party/awk/ "about 300 KB" "the One True AWK, 20250804, built as /bin/awk.efi (needs bison), from" \
        "FreeBSD's copy (commit ${AWK_COMMIT:0:12}): the original at github.com/onetrue-awk is gone"; then
    mkdir -p third_party/awk
    grep "  third_party/awk/" "$SUMS" | sed 's|^[0-9a-f]*  third_party/awk/||' | while read -r f; do
        get "$AWK_URL/$f" "third_party/awk/$f" || echo "  download failed: $f"
    done
    verify third_party/awk/
fi

# ---------------------------------------------------------------- llm.asm
if step "llm.asm" third_party/llm.asm/ "about 1 MB" "gpuchat's GPU code (MIT), commit ${LLM_COMMIT:0:12} of github.com/alesha-pro/llm.asm" \
        "(the 19 files gpuchat uses: see third_party/llm.asm/README.md)"; then
    mkdir -p "$TMP/llm"
    if get "$LLM_URL" "$TMP/llm.tar.gz" && tar -xzf "$TMP/llm.tar.gz" -C "$TMP/llm"; then
        src=$(echo "$TMP"/llm/*)
        grep "  third_party/llm.asm/" "$SUMS" | sed 's|^[0-9a-f]*  third_party/llm.asm/||' | while read -r f; do
            mkdir -p "third_party/llm.asm/$(dirname "$f")"; cp "$src/$f" "third_party/llm.asm/$f"
        done
        verify third_party/llm.asm/
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- mp3
if step "minimp3" third_party/minimp3/ "about 100 KB" "the mp3 decoder for listen and whisper (CC0: public domain)," \
        "commit ${MINIMP3_COMMIT:0:12} of github.com/lieff/minimp3"; then
    mkdir -p third_party/minimp3
    for f in minimp3.h LICENSE; do get "$MINIMP3_URL/$f" "third_party/minimp3/$f" || echo "  download failed: $f"; done
    verify third_party/minimp3/
fi
if step "shine 4.0.0" third_party/shine/ "about 1 MB" "the mp3 encoder for rec -mp3 (LGPL 2)," \
        "github.com/toots/shine, commit ${SHINE_COMMIT:0:12}"; then
    mkdir -p "$TMP/shine"
    if get "$SHINE_URL" "$TMP/shine.tar.gz" && tar -xzf "$TMP/shine.tar.gz" -C "$TMP/shine"; then
        src=$(echo "$TMP"/shine/*)
        grep "  third_party/shine/" "$SUMS" | sed 's|^[0-9a-f]*  third_party/shine/||' | while read -r f; do
            mkdir -p "third_party/shine/$(dirname "$f")"; cp "$src/$f" "third_party/shine/$f"
        done
        verify third_party/shine/
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- pictures
if step "stb_image" third_party/stb/ "about 400 KB" "reads JPEG, PNG, GIF ... for view and paint, and saves PNGs" \
        "(public domain or MIT), commit ${STB_COMMIT:0:12} of github.com/nothings/stb"; then
    mkdir -p third_party/stb
    for f in stb_image.h stb_image_write.h LICENSE; do get "$STB_URL/$f" "third_party/stb/$f" || echo "  download failed: $f"; done
    verify third_party/stb/
fi
if step "simplewebp" third_party/simplewebp/ "about 170 KB" "reads WebP pictures (Wikipedia's) for view, paint and wiki" \
        "(BSD), commit ${WEBP_COMMIT:0:12} of github.com/MikuAuahDark/simplewebp"; then
    mkdir -p third_party/simplewebp
    for f in simplewebp.h LICENSE.md PATENTS.md; do get "$WEBP_URL/$f" "third_party/simplewebp/$f" || echo "  download failed: $f"; done
    verify third_party/simplewebp/
fi

# ---------------------------------------------------------------- Wikipedia
if step "zstd decoder" third_party/zstd/ "about 100 KB" "unpacks the Kiwix .zim files wiki reads" \
        "(BSD), zstd 1.5.7's educational decoder, github.com/facebook/zstd"; then
    mkdir -p third_party/zstd
    get "$ZSTD_URL/doc/educational_decoder/zstd_decompress.c" third_party/zstd/zstd_decompress.c || echo "  download failed"
    get "$ZSTD_URL/doc/educational_decoder/zstd_decompress.h" third_party/zstd/zstd_decompress.h || echo "  download failed"
    get "$ZSTD_URL/LICENSE" third_party/zstd/LICENSE || echo "  download failed"
    verify third_party/zstd/
fi

# ---------------------------------------------------------------- spelling
if step "SCOWL en_US" third_party/scowl/ "about 200 KB" "the US English spelling dictionary for tvim and diary" \
        "(SCOWL's permissive licence), release $SCOWL_REL of github.com/en-wl/wordlist"; then
    mkdir -p "$TMP/scowl" third_party/scowl
    if get "$SCOWL_URL" "$TMP/scowl.zip" && tar -xf "$TMP/scowl.zip" -C "$TMP/scowl"; then
        for f in en_US.dic en_US.aff README_en_US.txt; do cp "$TMP/scowl/$f" third_party/scowl/; done
        verify third_party/scowl/
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- Bibles
if step "Bibles" bible/ "13 MB" "King James (KJVPCE), American Standard and Douay-Rheims (public domain)," \
        "from github.com/scrollmapper/bible_databases, commit ${BIBLE_COMMIT:0:12}"; then
    mkdir -p bible
    for pair in KJVPCE:kjv ASV:asv DRC:drc; do
        from=${pair%%:*} to=${pair##*:}
        get "$BIBLE_URL/$from.txt" "$TMP/$from.txt" && python3 tools/bible_convert.py "$TMP/$from.txt" "bible/$to.txt" >/dev/null
    done
    verify bible/
fi

# ---------------------------------------------------------------- NVIDIA
if step "NVIDIA GPU firmware" nvidia/ "a 344 MB download, 84 MB kept" \
        "for gpu and gpuchat: the GSP firmware from NVIDIA's Linux driver $NV_VERSION, from" \
        "download.nvidia.com, and two small boot programs from NVIDIA's open-source driver." \
        "It comes under NVIDIA's licence, shown before anything is unpacked: personal use on" \
        "hardware you own; don't share, publish or commit it (nvidia/ is git-ignored)."; then
    if ! command -v zstd >/dev/null; then echo "  needs zstd: brew install zstd"
    elif get "$NV_URL" "$TMP/nv.run"; then
        # The .run is a shell script with a zstd tar after it; we unpack it ourselves rather
        # than running NVIDIA's installer. Its header says where the archive starts.
        skip=$(head -n 20 "$TMP/nv.run" | sed -n 's/^skip=\([0-9]*\)$/\1/p')
        if [ -z "$skip" ] || ! tail -n +"$skip" "$TMP/nv.run" | zstd -dc | tar -x -C "$TMP" LICENSE firmware/gsp_ga10x.bin; then
            echo "  couldn't unpack it"
        else
            echo; echo "NVIDIA's licence follows (q to stop reading)."; read -r -p "Press Enter to read it. " _
            ${PAGER:-less} "$TMP/LICENSE"
            if ask "Do you accept NVIDIA's licence?"; then
                mkdir -p nvidia/firmware nvidia/open
                cp "$TMP/LICENSE" nvidia/LICENSE
                cp "$TMP/firmware/gsp_ga10x.bin" nvidia/firmware/
                for p in COPYING src/nvidia/generated/g_bindata_kgspGetBinArchiveBooterLoadUcode_GA102.c \
                         src/nvidia/generated/g_bindata_kgspGetBinArchiveGspRmBoot_GA102.c; do
                    get "$NV_OPEN_URL/$p" "nvidia/open/$(basename "$p")"
                done
                python3 tools/nvidia_boot.py nvidia/open nvidia/boot-ga10x.bin >/dev/null
                cat > nvidia/README.txt <<EOF
NVIDIA's firmware for the RTX 3050 Ti (GA107), from NVIDIA-Linux-x86_64-$NV_VERSION-no-compat32.run,
unpacked by tools/fetch.sh without running the installer.

  firmware/gsp_ga10x.bin   the GSP-RM firmware (RISC-V ELF), loaded onto the GPU unchanged
  LICENSE                  NVIDIA Driver License Agreement, accepted $(date +%Y-%m-%d)
  open/                    BooterLoad and GspRmBoot from NVIDIA's open-gpu-kernel-modules (MIT)
  boot-ga10x.bin           those two, packed by tools/nvidia_boot.py

Personal use on hardware you own only. Don't share, publish or commit these files, don't
modify them, and don't disassemble them (LICENSE sections 2.2, 2.3, 2.7, 2.9).
EOF
                verify nvidia/
            else echo "  not accepted: nothing kept"; fi
        fi
    else echo "  download failed"; fi
fi

# ---------------------------------------------------------------- classic BASIC games
if step "Super Star Trek" examples/classic/superstartrek.bas "24 KB" \
        "the 1978 BASIC game (Mike Mayfield, Bob Leedom; from David Ahl's BASIC Computer Games)," \
        "for TryonOS's BASIC: basic examples/classic/superstartrek.bas. Not TryonOS's to share," \
        "so it isn't kept in git; from github.com/coding-horror/basic-computer-games"; then
    mkdir -p examples/classic
    get "$SST_URL" examples/classic/superstartrek.bas && verify examples/classic/superstartrek.bas
fi
CLASSICS="01_Acey_Ducey/aceyducey 02_Amazing/amazing 03_Animal/animal 05_Bagels/bagels 43_Hammurabi/hammurabi
          44_Hangman/hangman 51_Hurkle/hurkle 55_Life/life 59_Lunar_LEM_Rocket/lunar 62_Mugwump/mugwump"
if step "Ten more classic BASIC games" examples/classic/aceyducey.bas "30 KB" \
        "Acey Ducey, Amazing, Animal, Bagels, Hammurabi, Hangman, Hurkle, Life, Lunar and Mugwump," \
        "from the same book and repository (public domain there), for TryonOS's BASIC:" \
        "basic examples/classic/hammurabi.bas"; then
    mkdir -p examples/classic
    for g in $CLASSICS; do               # each checked on its own (Super Star Trek may not be here)
        get "${SST_URL%/84_Super_Star_Trek/*}/$g.bas" "examples/classic/${g#*/}.bas" &&
            verify "examples/classic/${g#*/}.bas" >/dev/null || echo "  failed: ${g#*/}.bas"
    done
    echo "  done: the ones not listed as failed are here and checked"
fi

# ---------------------------------------------------------------- Game Boy test ROMs
GBT_COMMIT=c240dd7d700e5c0b00a7bbba52b53e4ee67b5f15
GBT_URL=https://raw.githubusercontent.com/retrio/gb-test-roms/$GBT_COMMIT
if step "Game Boy test ROMs" tests/gbc-roms/ "300 KB" \
        "for make gbc-test (checking gbc's emulator on the Mac; not copied to the stick):" \
        "Blargg's cpu_instrs, instr_timing and mem_timing (from github.com/retrio/gb-test-roms)," \
        "Matt Currie's dmg-acid2 and cgb-acid2 (MIT) with their reference pictures"; then
    mkdir -p tests/gbc-roms
    get "$GBT_URL/cpu_instrs/cpu_instrs.gb" tests/gbc-roms/cpu_instrs.gb &&
    get "$GBT_URL/instr_timing/instr_timing.gb" tests/gbc-roms/instr_timing.gb &&
    get "$GBT_URL/mem_timing/mem_timing.gb" tests/gbc-roms/mem_timing.gb &&
    get https://github.com/mattcurrie/dmg-acid2/releases/download/v1.0/dmg-acid2.gb tests/gbc-roms/dmg-acid2.gb &&
    get https://github.com/mattcurrie/cgb-acid2/releases/download/v1.1/cgb-acid2.gbc tests/gbc-roms/cgb-acid2.gbc &&
    get https://raw.githubusercontent.com/mattcurrie/dmg-acid2/master/img/reference-dmg.png tests/gbc-roms/dmg-acid2.png &&
    get https://raw.githubusercontent.com/mattcurrie/cgb-acid2/master/img/reference.png tests/gbc-roms/cgb-acid2.png &&
    verify tests/gbc-roms/
fi

# ---------------------------------------------------------------- Intel audio DSP firmware
SOF_VERSION=2026.09.2
SOF_URL=https://github.com/thesofproject/sof-bin/releases/download/v$SOF_VERSION/sof-bin-$SOF_VERSION.tar.gz
if step "Intel audio DSP firmware" sof/ "an 18 MB download, 600 KB kept" \
        "for the ThinkPad's built-in microphones (they're wired to Intel's audio DSP, which only runs" \
        "Intel-signed firmware): Sound Open Firmware $SOF_VERSION for Alder Lake (sof-adl.ri, IPC3)," \
        "its HDA + digital mic topology, and the licence (BSD), from github.com/thesofproject/sof-bin"; then
    if get "$SOF_URL" "$TMP/sof.tar.gz" && tar -xzf "$TMP/sof.tar.gz" -C "$TMP" \
            "sof-bin-$SOF_VERSION/sof/intel-signed/sof-adl.ri" \
            "sof-bin-$SOF_VERSION/sof-tplg/sof-hda-generic-2ch.tplg" \
            "sof-bin-$SOF_VERSION/LICENCE.Intel"; then
        mkdir -p sof
        cp "$TMP/sof-bin-$SOF_VERSION/sof/intel-signed/sof-adl.ri" sof/
        cp "$TMP/sof-bin-$SOF_VERSION/sof-tplg/sof-hda-generic-2ch.tplg" sof/
        cp "$TMP/sof-bin-$SOF_VERSION/LICENCE.Intel" sof/LICENCE.txt
        verify sof/
    fi
fi

# ---------------------------------------------------------------- models
model() {   # model file repo@revision remote-name size description
    local repo=${2%@*} rev=${2#*@}
    if step "$5" "models/$1" "$4" "from $HF/$repo (revision ${rev:0:12})"; then
        mkdir -p models
        # -C -: an interrupted download carries on where it stopped
        curl -fL --retry 3 -C - --progress-bar -o "models/$1.part" "$HF/$repo/resolve/$rev/$3" &&
            mv "models/$1.part" "models/$1" && verify "models/$1"
    fi
}
model qwen3-0.6b.gguf Qwen/Qwen3-0.6B-GGUF@23749fefcc72300e3a2ad315e1317431b06b590a Qwen3-0.6B-Q8_0.gguf "640 MB" "Qwen3 0.6B (small and quick; chat and gpuchat)"
model qwen3-4b-q4_k_m.gguf Qwen/Qwen3-4B-GGUF@bc640142c66e1fdd12af0bd68f40445458f3869b Qwen3-4B-Q4_K_M.gguf "2.5 GB" "Qwen3 4B Q4_K_M (fits a 4 GB GPU whole)"
model qwen3-8b.gguf Qwen/Qwen3-8B-GGUF@7c41481f57cb95916b40956ab2f0b139b296d974 Qwen3-8B-Q8_0.gguf "8.7 GB" "Qwen3 8B Q8_0 (the best; part on the GPU, part on the CPU)"

# ---------------------------------------------------------------- the say voice
if step "Say voice" models/pocket-tts/ "230 MB" \
        "Kyutai's Pocket TTS and its eight voices, for say, chat's spoken replies and hey paddy" \
        "(CC BY 4.0; two voices are non-commercial: see help credits), from $HF/kyutai"; then
    python3 tools/fetch_voice.py && verify models/pocket-tts/
fi

# ---------------------------------------------------------------- whisper (speech to text)
WHISPER=ggerganov/whisper.cpp@5359861c739e955e79d9a303bcbc70fb988958b1
model ggml-tiny.en.bin $WHISPER ggml-tiny.en.bin "78 MB" "Whisper tiny.en (quick; what hey paddy uses)"
model ggml-base.en.bin $WHISPER ggml-base.en.bin "148 MB" "Whisper base.en"
model ggml-small.en.bin $WHISPER ggml-small.en.bin "488 MB" "Whisper small.en"
model ggml-medium.en.bin $WHISPER ggml-medium.en.bin "1.5 GB" "Whisper medium.en"
model ggml-large-v3.bin $WHISPER ggml-large-v3.bin "3.1 GB" "Whisper large-v3 (the best, and every language; slow on the CPU)"

echo
echo "Done. make usb copies what's here to the stick."
