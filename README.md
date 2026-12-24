# SPR Recomp

[简体中文](README.zh-CN.md) · [中文联机指南](docs/lan.zh-CN.md) · [Windows LAN guide](docs/lan.md)

## Windows local play and UU cloud LAN

Play with two to four people on a local network or in a shared UU cloud LAN room.
Run `SPR-LAN.cmd` in the installed game folder or use `spr-recomp.exe --lan`.
Press **F1** or **Esc** in the game and open **LAN**. For UU, first join the same
room in the UU client and leave it connected. The host selects **Copy invite** and
sends it privately. Guests select **Paste invite** to check the connection.
Everyone chooses **Local Play** at the ship radio to form the party.
The usual launch stays offline. This branch keeps the Vulkan batching changes below.

See [the Windows LAN guide](docs/lan.md) for setup, validation and current limitations.
Everyone needs the same build and matching game version on their own PC.

## Vulkan performance branch · Batching uniform buffer writes

This branch targets the slowdown during the boss fight on floor B3 of Chowda Buried Ruins
([upstream issue #12](https://github.com/Elie-0066/SPR-Recomp-Project/issues/12)).
To try it, follow the [build instructions](https://github.com/Elie-0066/SPR-Recomp-Project/blob/raiders/README.md#build)
from a checkout of this branch.

### Where the renderer spends time

In one run, the B3 fight averaged about **12,800 deferred uniform buffer updates per frame**.
The original renderer recorded a separate Vulkan copy for each update, even when several writes
replaced the same bytes before the next pass. This also left overlapping copies without a write-to-write
dependency.

### What changes

Each draw still sees the uniforms it needs at that point in the command stream. At the existing
[flush point](runtime/vk_exec_draw.c), the renderer [merges the written ranges](runtime/vk_ub_batch.h)
and applies their data in order. Later writes replace only the bytes they cover. Untouched gaps stay intact.
One `vkCmdCopyBuffer` then writes the resulting disjoint regions for each batch.

Each batch uses one buffer mapping and accepts up to 256 ranges and 512 KiB of input. The renderer
splits larger runs, falls back to individual copies when needed and orders successive copies with a
transfer barrier. Draw order, pass boundaries and the queue submission policy stay unchanged.

### What we measured

On Windows with an RTX 5070 Ti (driver 617.42), an instrumented build averaged **59.96 FPS** over
840 B3 frames with batching enabled and the original submission policy. Batching stayed on throughout
the run, so this figure alone cannot tell us the FPS gain. In the other 840 frames, lowering the first
submission threshold from 1 ms to 0.25 ms never triggered an earlier submission. That experiment
stays out of this branch.

The table compares batching off and on in a local synthetic Vulkan test. Each value is the median
time from submission to fence completion, including a midpoint buffer snapshot. Lower is better.

| Writes per submission | RTX 5070 Ti | AMD Radeon integrated GPU | Samples per setting |
| --- | ---: | ---: | ---: |
| 13,000 writes reusing 8 ranges | 10.81 → 0.42 ms | 2.67 → 0.48 ms | 100 |
| 600 writes, 300 disjoint ranges per half | 0.81 → 0.79 ms | 0.22 → 0.23 ms | 28 |

The probe ran with mirror staging disabled. Sparse writes showed little benefit. The AMD results
cover the probe only. Both GPUs passed byte-for-byte readback and Vulkan synchronization validation
with batching enabled.

### How to compare

Raiders enables batching by default. Set `TOTK_UB_BATCH=0` before launch to restore the original
copy path, or `TOTK_UB_BATCH=1` to enable batching. For an in-session comparison, set
`TOTK_UB_BATCH=ab` and `TOTK_AB=1` to alternate off, on, on, off in one-second blocks of game time.

Run `python tests/vk_ub_batch_test.py --cc clang` from the repository root to check the copy logic
against ordered writes on the CPU. The test runs without game files or a Vulkan SDK.

---

## Upstream project

[SPR Recomp](https://github.com/Elie-0066/SPR-Recomp-Project) by [Elie-0066](https://github.com/Elie-0066).
