#!/bin/sh
# make usb-format DISK=/dev/diskN [FAT=256M]: ERASES a USB stick and lays it out for TryonOS:
#   the first MB    the partition table, and room for the BIOS boot code (make usb-bios)
#   partition 1     FAT32 "BOOT", FAT big (256 MB if not given): only what PCs boot from (they
#                   can't boot from exFAT). TryonOS shows it as /boot.
#   partition 2     exFAT "TRYONOS", the rest of the stick: everything else, TryonOS's / (/bin,
#                   /home, ...), with no 4 GB limit on a file. Big things go in /data, a folder
#                   each (/data/models, /data/wikipedia). make usb USB=/Volumes/TRYONOS fills both.
# Disk Utility can't do this layout: its MBR partitions start 63 sectors in, where the BIOS code
# needs 704. Checks like usb-bios: the disk must be external, and you type "erase" to go on.
# May ask for your password (sudo) to write to the disk.
set -e
DISK=$1
FAT=${2:-256M}
case "$DISK" in /dev/disk[0-9]*) ;; *) echo "usage: make usb-format DISK=/dev/diskN [FAT=256M]  (see: diskutil list external)"; exit 1;; esac
case "$DISK" in *s[0-9]*) echo "$DISK is a partition: give the whole disk, like /dev/disk4"; exit 1;; esac
info=$(diskutil info "$DISK") || { echo "no disk $DISK"; exit 1; }
echo "$info" | grep -q "Device Location: *External" || echo "$info" | grep -q "Removable Media: *Removable" || {
  echo "$DISK is not an external disk: refusing to erase it"; exit 1; }
echo "$info" | grep -q "Internal: *Yes" && { echo "$DISK is an internal disk: refusing to erase it"; exit 1; }

total=$(echo "$info" | sed -n 's/.*exactly \([0-9]*\) 512-Byte-Units.*/\1/p')
[ -n "$total" ] && [ "$total" -lt 4294967296 ] || { echo "$DISK: size unknown, or over 2 TB (an MBR can't reach past that)"; exit 1; }
case "$FAT" in
  *G) fat=$(( ${FAT%G} * 2097152 ));;
  *M) fat=$(( ${FAT%M} * 2048 ));;
  *) echo "FAT=$FAT: give a size like 16G or 8000M"; exit 1;;
esac
start1=2048
start2=$(( (start1 + fat + 2047) / 2048 * 2048 ))
size2=$(( (total - start2) / 2048 * 2048 ))
[ "$fat" -ge 131072 ] || { echo "FAT=$FAT: FAT32 needs at least 64M"; exit 1; }
[ "$size2" -ge 131072 ] || { echo "FAT=$FAT leaves less than 64 MB for the exFAT part of this $((total / 2048)) MB disk"; exit 1; }

echo "$info" | grep -E 'Device / Media Name|Disk Size' | sed 's/^ */  /'
echo "  will become: BOOT (FAT32) $((fat / 2048)) MB, then TRYONOS (exFAT) $((size2 / 2048)) MB"
echo "EVERYTHING on $DISK will be erased."
printf 'Type "erase" to go on: '
read answer
[ "$answer" = erase ] || { echo "nothing changed"; exit 1; }

RDISK=/dev/r${DISK#/dev/}
SUDO=; [ -w "$RDISK" ] || SUDO=sudo
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
# The partition table: two entries, LBA only (no cylinder/head/sector numbers: 0xfe 0xff 0xff).
python3 -I -c '
import os, struct, sys
s1, n1, s2, n2 = map(int, sys.argv[1:5])
chs = bytes([0xfe, 0xff, 0xff])
part = lambda boot, kind, start, n: bytes([boot]) + chs + bytes([kind]) + chs + struct.pack("<II", start, n)
mbr = bytearray(512)
mbr[440:444] = os.urandom(4)                        # the disk signature
mbr[446:478] = part(0x80, 0x0c, s1, n1) + part(0, 0x07, s2, n2)   # FAT32 (LBA), exFAT
mbr[510:512] = b"\x55\xaa"
sys.stdout.buffer.write(mbr)' $start1 $fat $start2 $size2 > "$T/mbr"
diskutil unmountDisk "$DISK" >/dev/null
$SUDO dd if=/dev/zero of="$RDISK" bs=1m count=1 2>/dev/null                   # the old table and boot code
$SUDO dd if="$T/mbr" of="$RDISK" bs=512 count=1 2>/dev/null
for s in $start1 $start2; do                                                   # old file systems' first MB
  $SUDO dd if=/dev/zero of="$RDISK" bs=512 seek=$s count=2048 2>/dev/null; done
sleep 2                                                                        # macOS reads the new table
diskutil unmountDisk "$DISK" >/dev/null 2>&1 || true
[ -e "${DISK}s2" ] || { echo "macOS hasn't seen the new partitions: unplug the stick, plug it back in, and run this again"; exit 1; }
spc=1; [ "$fat" -ge 2097152 ] && spc=8                                      # FAT32 needs 65525+ clusters
$SUDO newfs_msdos -F 32 -c $spc -v BOOT "${RDISK}s1" >/dev/null
$SUDO newfs_exfat -v TRYONOS "${RDISK}s2" >/dev/null
diskutil mountDisk "$DISK" >/dev/null
echo "Done. Next: make usb USB=/Volumes/TRYONOS (it fills BOOT too), then make usb-bios DISK=$DISK"
echo "for BIOS PCs. Big things go in /Volumes/TRYONOS/data, a folder each: models/, wikipedia/ ..."
