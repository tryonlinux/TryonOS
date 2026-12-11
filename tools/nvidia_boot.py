#!/usr/bin/env python3
# Packs the two small NVIDIA programs the GPU driver's stage 2 needs into one file for the
# stick, nvidia/boot-ga10x.bin, from NVIDIA's open-gpu-kernel-modules source (MIT licensed,
# release 610.43.02, the same as the GSP firmware; see TODO.md, the GPU entry):
#   BooterLoad (runs on the GPU's SEC2 falcon: checks and starts NVIDIA's firmware)
#   GspRmBoot  (the RISC-V bootloader the GSP runs first)
#   python3 tools/nvidia_boot.py nvidia/open nvidia/boot-ga10x.bin
# The layout (all little-endian u32s, then the parts, each at a 4 KB boundary) is the
# NV_BOOT struct in src/drivers/gpu/nvidia/nvidia.h. Made the way llm.asm's
# tests/extract_ga102_blobs.py does it.
import pathlib, re, struct, sys, zlib


def arrays(path):
    out = {}
    for m in re.finditer(r"(\w+)_data\[\]\s*=\s*\{([^}]+)\};", path.read_text()):
        raw = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", m.group(2)))
        try:
            raw = zlib.decompress(raw, -15)
        except zlib.error:
            pass
        out[m.group(1)] = raw
    return out


def get(d, suffix):
    return next(v for k, v in d.items() if k.endswith(suffix))


src, dst = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
bl = arrays(src / "g_bindata_kgspGetBinArchiveBooterLoadUcode_GA102.c")
rb = arrays(src / "g_bindata_kgspGetBinArchiveGspRmBoot_GA102.c")

bl_img = get(bl, "BINDATA_LABEL_IMAGE_PROD")
bl_sigs = get(bl, "BINDATA_LABEL_SIG_PROD")
hdr = struct.unpack("<9I", get(bl, "BINDATA_LABEL_HEADER_PROD"))
# osCodeOff, osCodeSize, osDataOff, osDataSize, numApps, appCodeOff, appCodeSize, appDataOff, appDataSize
patch_loc = struct.unpack("<I", get(bl, "BINDATA_LABEL_PATCH_LOC"))[0]
meta = struct.unpack("<3I", get(bl, "BINDATA_LABEL_PATCH_META"))
nsigs = struct.unpack("<I", get(bl, "BINDATA_LABEL_NUM_SIGS"))[0]
assert hdr[4] == 1 and len(bl_sigs) % nsigs == 0

rb_img = get(rb, "BINDATA_LABEL_UCODE_IMAGE_PROD")
desc = struct.unpack("<15I", get(rb, "BINDATA_LABEL_UCODE_DESC_PROD")[:60])
# RM_RISCV_UCODE_DESC: ... [7] appVersion, [8] manifestOffset, [10] monitorDataOffset, [12] monitorCodeOffset

def page(n): return (n + 4095) & ~4095

HEADER = 4096
bl_at = HEADER
sig_at = bl_at + page(len(bl_img))
rb_at = sig_at + page(len(bl_sigs))
fields = [
    0x31544f42,                             # "BOT1"
    bl_at, len(bl_img), hdr[5], hdr[6], hdr[2], hdr[3], patch_loc, meta[1], meta[2],
    sig_at, nsigs, len(bl_sigs) // nsigs,
    rb_at, len(rb_img), desc[7], desc[8], desc[10], desc[12],
]
out = bytearray(rb_at + page(len(rb_img)))
struct.pack_into(f"<{len(fields)}I", out, 0, *fields)
out[bl_at:bl_at + len(bl_img)] = bl_img
out[sig_at:sig_at + len(bl_sigs)] = bl_sigs
out[rb_at:rb_at + len(rb_img)] = rb_img
dst.write_bytes(out)
print(f"{dst}: BooterLoad {len(bl_img)} bytes (code at {hdr[5]:#x}, {hdr[6]:#x} bytes; data at {hdr[2]:#x}, "
      f"{hdr[3]:#x} bytes; signature at {patch_loc:#x}, engines {meta[1]:#x}, ucode {meta[2]}, "
      f"{nsigs} signatures of {len(bl_sigs) // nsigs}), GspRmBoot {len(rb_img)} bytes "
      f"(app version {desc[7]}, manifest {desc[8]:#x}, data {desc[10]:#x}, code {desc[12]:#x})")
