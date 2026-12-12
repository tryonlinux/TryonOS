#!/bin/bash
# mic_capture.sh: run on the ThinkPad under Linux (Arch/Omarchy) to collect everything TryonOS
# needs to drive the built-in digital microphones through Intel's audio DSP (SOF).
#
#   bash mic-capture.sh          from the USB stick; asks for sudo
#
# It only reads, plus: a 5-second recording from the built-in mics (with the kernel's SOF debug
# messages switched on while it records), and, if you say yes, restarting the sound driver once
# so the DSP's whole start-up (firmware load, topology) is logged too. Sound stops for a few
# seconds then; nothing is changed permanently. Everything goes in a folder beside this script.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/mic-capture-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT" || { echo "can't make $OUT"; exit 1; }
LOG="$OUT/00-run.log"
say() { echo "== $*" | tee -a "$LOG"; }
# run name command...: the output goes to name.txt (errors too), never stops the script
run() { local f="$OUT/$1.txt"; shift; { echo "\$ $*"; "$@"; } >"$f" 2>&1; echo "   $(basename "$f")" >>"$LOG"; }
srun() { local f="$OUT/$1.txt"; shift; { echo "\$ sudo $*"; sudo "$@"; } >"$f" 2>&1; echo "   $(basename "$f")" >>"$LOG"; }
have() { command -v "$1" >/dev/null 2>&1; }

say "TryonOS mic capture, output in $OUT"
sudo -v || { echo "needs sudo"; exit 1; }

# ------------------------------------------------------------------ the machine
say "machine"
run system        sh -c 'uname -a; cat /etc/os-release; echo; cat /proc/cmdline'
srun dmi          sh -c 'for f in sys_vendor product_name product_version board_name bios_version bios_date; do printf "%s: " $f; cat /sys/class/dmi/id/$f; done'
run cpu           sh -c 'grep -m1 "model name" /proc/cpuinfo; nproc'
have lspci && srun lspci-audio lspci -nnvvvk -s 00:1f.3
have lspci && run lspci-all lspci -nn
run modules       sh -c 'lsmod | grep -iE "snd|sof|soundwire|dmic|hda" '
run module-params sh -c 'for m in /sys/module/snd_sof* /sys/module/snd_intel_dspcfg /sys/module/snd_hda_intel /sys/module/snd_sof_intel_hda*; do [ -d "$m/parameters" ] || continue; for p in "$m"/parameters/*; do printf "%s = " "$p"; cat "$p" 2>&1; done; done'
run modprobe-conf sh -c 'cat /etc/modprobe.d/*.conf 2>/dev/null'

# ------------------------------------------------------------------ ACPI: how the mics are wired
say "ACPI tables (NHLT has the mic wiring and format blobs)"
mkdir -p "$OUT/acpi"
for t in NHLT DSDT; do sudo cat /sys/firmware/acpi/tables/$t >"$OUT/acpi/$t.bin" 2>/dev/null || rm -f "$OUT/acpi/$t.bin"; done
for t in /sys/firmware/acpi/tables/SSDT*; do [ -e "$t" ] && sudo cat "$t" >"$OUT/acpi/$(basename "$t").bin" 2>/dev/null; done
sudo chown -R "$(id -u):$(id -g)" "$OUT/acpi" 2>/dev/null
have acpidump && srun acpidump acpidump

# ------------------------------------------------------------------ the sound system as Linux sees it
say "ALSA"
run asound        sh -c 'for f in /proc/asound/version /proc/asound/cards /proc/asound/devices /proc/asound/pcm; do echo "--- $f"; cat $f; done'
run asound-codecs sh -c 'for f in /proc/asound/card*/codec#*; do echo "--- $f"; cat "$f"; done'
run asound-pcm    sh -c 'for f in /proc/asound/card*/pcm*/info /proc/asound/card*/pcm*/sub0/info; do echo "--- $f"; cat "$f"; done'
have arecord && run arecord-l arecord -l
have arecord && run arecord-L arecord -L
have aplay && run aplay-l aplay -l
have amixer && run amixer sh -c 'for c in /proc/asound/card[0-9]*; do n=${c##*card}; echo "=== card $n"; amixer -c $n contents; done'
have pactl && run pactl sh -c 'pactl info; pactl list short sources; pactl list sources'
have wpctl && run wpctl wpctl status

# ------------------------------------------------------------------ firmware and topology files
say "kernel log and firmware files"
srun dmesg-boot dmesg
run fw-names sh -c "grep -ihE 'sof|topology|tplg|firmware|nhlt|dmic|dsp' '$OUT/dmesg-boot.txt'"
mkdir -p "$OUT/firmware"
# the files Linux says it loaded, and every Alder Lake one beside them (they may be .zst or .xz)
for d in /lib/firmware/intel/sof /lib/firmware/intel/sof-ipc4/adl /lib/firmware/intel/sof-tplg /lib/firmware/intel/sof-ipc4-tplg /lib/firmware/intel/sof-ace-tplg; do
    [ -d "$d" ] || continue
    find "$d" -maxdepth 2 \( -iname '*adl*' -o -iname 'sof-hda-generic*' \) | while read -r f; do
        rel=${f#/lib/firmware/}; mkdir -p "$OUT/firmware/$(dirname "$rel")"; cp -L "$f" "$OUT/firmware/$rel" 2>/dev/null
    done
done
grep -ohE 'intel/[A-Za-z0-9_./-]+\.(ri|tplg|bin)' "$OUT/dmesg-boot.txt" | sort -u | while read -r rel; do
    for f in /lib/firmware/$rel /lib/firmware/$rel.zst /lib/firmware/$rel.xz; do
        [ -e "$f" ] && { mkdir -p "$OUT/firmware/$(dirname "$rel")"; cp -L "$f" "$OUT/firmware/$(dirname "$rel")/"; }
    done
done
run firmware-list sh -c "cd '$OUT/firmware' && find . -type f -exec ls -l {} + ; ls -la /lib/firmware/intel/ 2>&1"
have pacman && run packages sh -c 'pacman -Q | grep -iE "sof|alsa|linux|pipewire|wireplumber|firmware"'

# ------------------------------------------------------------------ the DSP's own state (debugfs)
say "SOF debugfs"
srun sof-debugfs sh -c 'mount | grep -q debugfs || mount -t debugfs none /sys/kernel/debug; ls -laR /sys/kernel/debug/sof 2>&1 | head -300'
mkdir -p "$OUT/sof-debugfs"
for f in fw_version fw_regs hda dsp ipc_msg_inject probe_points; do
    sudo test -f /sys/kernel/debug/sof/$f && sudo timeout 3 cat /sys/kernel/debug/sof/$f >"$OUT/sof-debugfs/$f" 2>&1
done

# ------------------------------------------------------------------ logging switched on
# Dynamic debug prints every IPC message; sof_debug's payload bit (0x800 in recent kernels) dumps
# their bytes; the ftrace sof events add timing. All are undone at the end.
T=/sys/kernel/tracing; [ -d $T ] || T=/sys/kernel/debug/tracing
OLD_SOFDBG=$(cat /sys/module/snd_sof/parameters/sof_debug 2>/dev/null || echo "")
debug_on() {
    for m in snd_sof snd_sof_pci snd_sof_intel_hda_common snd_sof_intel_hda snd_sof_pci_intel_tgl snd_sof_intel_hda_generic snd_sof_intel_hda_mlink; do
        echo "module $m +p" | sudo tee /sys/kernel/debug/dynamic_debug/control >/dev/null 2>&1
    done
    [ -n "$OLD_SOFDBG" ] && printf '%d' $(( OLD_SOFDBG | 0x800 | 0x200 )) | sudo tee /sys/module/snd_sof/parameters/sof_debug >/dev/null 2>&1
    for e in sof sof_intel; do [ -d $T/events/$e ] && echo 1 | sudo tee $T/events/$e/enable >/dev/null; done
    echo | sudo tee $T/trace >/dev/null 2>&1
    echo 1 | sudo tee $T/tracing_on >/dev/null 2>&1
}
debug_off() {
    for m in snd_sof snd_sof_pci snd_sof_intel_hda_common snd_sof_intel_hda snd_sof_pci_intel_tgl snd_sof_intel_hda_generic snd_sof_intel_hda_mlink; do
        echo "module $m -p" | sudo tee /sys/kernel/debug/dynamic_debug/control >/dev/null 2>&1
    done
    [ -n "$OLD_SOFDBG" ] && echo "$OLD_SOFDBG" | sudo tee /sys/module/snd_sof/parameters/sof_debug >/dev/null 2>&1
    for e in sof sof_intel; do [ -d $T/events/$e ] && echo 0 | sudo tee $T/events/$e/enable >/dev/null; done
}
trap debug_off EXIT

# ------------------------------------------------------------------ a recording, logged
say "recording 5 seconds from the built-in mics: talk or tap near the laptop"
DMIC=$(arecord -l 2>/dev/null | grep -iE 'dmic' | head -1 | sed -E 's/^card ([0-9]+):.*device ([0-9]+):.*/hw:\1,\2/')
echo "dmic device: ${DMIC:-none found}" >>"$LOG"
debug_on
MARK=$(sudo dmesg | wc -l)
if [ -n "$DMIC" ]; then
    # straight to the hardware first (what TryonOS will do), then through PipeWire if that's busy
    run record-hw arecord -D "$DMIC" -f S16_LE -r 48000 -c 2 -d 5 -v "$OUT/dmic-hw.wav"
    if [ ! -s "$OUT/dmic-hw.wav" ]; then run record-default arecord -f S16_LE -r 48000 -c 2 -d 5 -v "$OUT/dmic-default.wav"; fi
    run record-hw-4ch arecord -D "$DMIC" -f S32_LE -r 48000 -c 4 -d 2 -v "$OUT/dmic-hw-4ch-s32.wav"
else
    run record-default arecord -f S16_LE -r 48000 -c 2 -d 5 -v "$OUT/dmic-default.wav"
fi
sudo dmesg | tail -n +"$((MARK + 1))" >"$OUT/dmesg-record.txt"
sudo cat $T/trace >"$OUT/ftrace-record.txt" 2>/dev/null
for f in fw_regs; do sudo test -f /sys/kernel/debug/sof/$f && sudo timeout 3 cat /sys/kernel/debug/sof/$f >"$OUT/sof-debugfs/$f-after-record" 2>&1; done

# ------------------------------------------------------------------ optional: the whole start-up
echo
read -r -p "Also restart the sound driver once, to log the DSP's firmware load and setup? Sound stops for a few seconds. [y/N] " a
case "$a" in y|Y|yes)
    say "restarting the SOF driver with logging on"
    systemctl --user stop pipewire.socket pipewire-pulse.socket pipewire wireplumber pipewire-pulse 2>/dev/null
    echo | sudo tee $T/trace >/dev/null 2>&1
    MARK=$(sudo dmesg | wc -l)
    run reload sh -c 'sudo modprobe -r snd_sof_pci_intel_tgl; echo "removed: $?"; sleep 2; sudo modprobe snd_sof_pci_intel_tgl; echo "loaded: $?"; sleep 6'
    debug_on
    sudo dmesg | tail -n +"$((MARK + 1))" >"$OUT/dmesg-startup.txt"
    sudo cat $T/trace >"$OUT/ftrace-startup.txt" 2>/dev/null
    systemctl --user start pipewire.socket pipewire-pulse.socket pipewire wireplumber pipewire-pulse 2>/dev/null
    if [ -n "$DMIC" ]; then
        echo | sudo tee $T/trace >/dev/null 2>&1
        MARK=$(sudo dmesg | wc -l)
        run record-after-reload arecord -D "$DMIC" -f S16_LE -r 48000 -c 2 -d 3 "$OUT/dmic-after-reload.wav"
        sudo dmesg | tail -n +"$((MARK + 1))" >"$OUT/dmesg-record2.txt"
        sudo cat $T/trace >"$OUT/ftrace-record2.txt" 2>/dev/null
    fi
    ;;
esac

debug_off; trap - EXIT
sudo chown -R "$(id -u):$(id -g)" "$OUT" 2>/dev/null
sync
say "done: $OUT ($(du -sh "$OUT" | cut -f1)). Put the stick back in the Mac."
