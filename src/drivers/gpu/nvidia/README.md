# NVIDIA driver attribution

This driver includes C ports and adaptations of the NVIDIA driver code in
[llm.asm](https://github.com/alesha-pro/llm.asm), by Alexey Fateev (alesha-pro).

Copyright (c) 2026 Alexey Fateev (alesha-pro).

The llm.asm portions are provided under the MIT license. The full copyright
and permission notice is included in [third_party/llm.asm/LICENSE](../../../../third_party/llm.asm/LICENSE).
Preserve that notice when redistributing these portions or substantial copies
of them.

The upstream version used by this project is commit
`4329d9dd47dbe6484dba1863e0409ae3583f8409`. Its
[NVIDIA driver sources](https://github.com/alesha-pro/llm.asm/tree/4329d9dd47dbe6484dba1863e0409ae3583f8409/00-engine/baremetal/drivers/nvidia_ga10x)
correspond to these local files:

| Local file | Upstream source |
| --- | --- |
| `falcon.c` | `ga10x_m1.inc` (Falcon reset, DMA and execution) |
| `fwsec.c` | `ga10x_m1.inc`, `vbios_fwsec.asm` |
| `gsp.c` | `ga10x_m1.inc`, `vbios_fwsec.asm`, `r610_rpc.asm` (firmware startup, memory layout and message structures) |
| `msgq.c` | `r610_rpc.asm` |
| `compute.c` | `ga10x_m2.inc`, `gmmu_v2.asm` |

These are adaptations for TryonOS, rather than unchanged upstream files.
Existing references to other sources in the code remain applicable; this
notice identifies the llm.asm contributions.
