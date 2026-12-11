#!/bin/sh
# Makes a TryonOS USB stick (already set up with make usb) also boot on PCs with a BIOS, by
# writing the BIOS boot code into the stick's first megabyte, before its FAT32 partition:
# sector 0's boot code (its partition table is kept), the loader, and the bridge.
#   make usb-bios DISK=/dev/disk4     (diskutil list shows which diskN is the stick)
# Checks first: the disk is external, uses an MBR partition table (Disk Utility: "Master Boot
# Record"; a GUID one keeps its own tables where the loader goes), and its first partition
# starts far enough in. Asks for your password (sudo) to write to the disk.
set -e
DISK=$1
B=build/bios
case "$DISK" in /dev/disk[0-9]*) ;; *) echo "usage: make usb-bios DISK=/dev/diskN  (see: diskutil list external)"; exit 1;; esac
case "$DISK" in *s[0-9]*) echo "$DISK is a partition: give the whole disk, like /dev/disk4"; exit 1;; esac
info=$(diskutil info "$DISK") || { echo "no disk $DISK"; exit 1; }
echo "$info" | grep -q "Device Location: *External" || echo "$info" | grep -q "Removable Media: *Removable" || {
  echo "$DISK is not an external disk: refusing to write to it"; exit 1; }
echo "$info" | grep -q "Internal: *Yes" && { echo "$DISK is an internal disk: refusing to write to it"; exit 1; }
echo "$info" | grep -q "FDisk_partition_scheme" || {
  echo "$DISK doesn't have an MBR partition table. Reformat it in Disk Utility as MS-DOS (FAT),"
  echo "scheme Master Boot Record, then make usb and make usb-bios again."; exit 1; }
offset=$(diskutil info "${DISK}s1" | awk -F: '/Partition Offset/ {print $2}' | awk '{print $1}')
[ -n "$offset" ] && [ "$offset" -ge $((704 * 512)) ] || {
  echo "the first partition starts too early (at byte $offset; we need 704 sectors before it)"; exit 1; }
echo "$(echo "$info" | grep -E 'Device / Media Name|Disk Size' | sed 's/^ *//')"
printf "Write the BIOS boot code to %s? (y/n) " "$DISK"
read answer
[ "$answer" = y ] || { echo "nothing written"; exit 1; }

T=$(mktemp -d)
diskutil unmountDisk "$DISK" >/dev/null
sudo dd if="$DISK" of="$T/area" bs=512 count=1 2>/dev/null            # keep its partition table
dd if=$B/mbr.bin of="$T/area" bs=440 count=1 conv=notrunc 2>/dev/null
printf '\200' | dd of="$T/area" bs=1 seek=446 conv=notrunc 2>/dev/null  # the partition: "active"
dd if=$B/boot.bin of="$T/area" bs=512 seek=1 conv=notrunc 2>/dev/null
dd if=$B/bridge.efi of="$T/area" bs=512 seek=64 conv=notrunc 2>/dev/null
dd if=/dev/zero of="$T/area" bs=512 seek=703 count=1 conv=notrunc 2>/dev/null   # 704 sectors in all
sudo dd if="$T/area" of="${DISK%disk*}rdisk${DISK##*disk}" bs=512 count=704 2>/dev/null
rm -r "$T"
diskutil mountDisk "$DISK" >/dev/null
echo "Done: the stick now boots on BIOS PCs too (and still on UEFI ones)."
