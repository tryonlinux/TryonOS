The parts of llm.asm (github.com/alesha-pro/llm.asm, MIT license: see LICENSE) that gpuchat
uses, unchanged, from commit 4329d9dd47dbe6484dba1863e0409ae3583f8409 (2026-12-06), in their
original folders:

- 00-engine/kernels/sm86/dense/gpu_model.asm: runs a Qwen3 model on the GPU: puts the weights
  in video memory, and chains its GPU programs for reading a prompt and for each new token.
- kernels_sm86.asm (with kernels_*, matvec_128.inc, q4k/): the GPU programs, Ampere (SM86)
  machine code written by hand with the NASM macros in sass_sm86.inc.
- gguf_loader.asm: reads a GGUF model file. sampling.asm: GPU-side token picking settings.
- shared/math.asm: the rope angles and exp (isa.inc: its AVX macros). constants.inc,
  gguf_consts.inc, nvrm_consts.inc.

They aren't kept in git: `make fetch` downloads that commit and keeps these files, each checked
against tools/fetch.sha256.

The Makefile assembles them with NASM (brew install nasm) as Windows-style objects
(-f win64) and links them into gpuchat.efi. src/bin/gpuchat.c supplies what they expect
from Linux and from llm.asm's own GPU driver (nvrm.asm), on top of TryonOS's driver
(src/drivers/gpu/nvidia).
