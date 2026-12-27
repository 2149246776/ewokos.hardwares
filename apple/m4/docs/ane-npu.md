# Apple M4 (T8132) Neural Engine — EwokOS C driver

## Hardware facts (from the M4 ADT + Linux reference driver)

| Block | Physical | Notes |
| --- | --- | --- |
| ANE engine | `0x5_0000_0000` (32 MiB) | `CPU_CONTROL 0x1600044`, `DOORBELL 0x1884000`, `IRQ_PENDING 0x188c000`, `IRQ_ACK 0x1890000`, GPIO block `0x1880020` |
| ANE DARTs | `0x5_0180_0000`, `0x5_0182_0000`, `0x5_0184_0000` | 16 streams each, 16 KiB pages, 42-bit IAS; SID 0 used |
| PMGR | `0x3_8070_0000` | `ps_ane_sys 0x570`, `ane_mpm 0xc000`, `ane_cpu 0xc008`, `ane_td 0xc010`, `ane_base 0xc018` |
| Preloaded firmware __TEXT | `0x1_0000_ab8_0000` (0xc0000) | mapped at IOVA `1<<40` |
| Preloaded firmware __DATA | `0x1_0000_d78_0000` (0x2ac000) | mapped at IOVA `(1<<40)+0xc0000` |

The firmware image is preloaded by iBoot and lives below `APPLE_M4_RAM_BASE`, so the EwokOS
allocator does not overwrite it. The engine requires a PMGR reset pulse on `ps_ane_cpu`
and `ps_ane_td` before it will execute the preloaded image; after reset the driver maps
the firmware and its private arenas through all three ANE DARTs and bootstraps the
Chinook/ANE IPC firmware over the shared-memory mailbox protocol.

## Driver (`system/libs/bsp/src/bsp_ane.c`)

User-space polled driver, no kernel changes:

1. Maps engine/PMGR MMIO with `SYS_MEM_MAP`, powers and resets the ANE PMGR domains.
2. Allocates the shared boot arena (`WINDOW+0x36c000..0x12e8000`), 5-page static metadata
   arena and 10-page tensor arena; maps them at the fixed ANE IOVAs through all three
   DARTs using `bsp_dart_hw_*`.
3. Bootstraps the firmware through the GPIO handshake (`BOOT_READY 0x08042006`), reads
   the IPC channel table, configures the IO/config commands and obtains the 24 MHz timer.
4. Implements the host IPC service: `SHAREDMALLOC` allocations, `IO_T2H` completion
   notifications, resident-program upload (`0x200` load / `0x202` context create),
   program switch (`0x203`/`0x201`) and task-chain submit (`0x20c`, 405 words) over
   `DATA_CHAIN_H2T`.
5. Keeps a snapshot of the firmware writable data segment, restores it on
   shutdown/failure, and power-cycles the ANE PMGR domains (`ps_ane_cpu`, `ps_ane_td`,
   `ps_ane_base`, `ps_ane_mpm`, `ps_ane_sys`) between runs. The ANE task-manager state
   survives a CPU-only reset, so the full PMGR power cycle is required for repeated
   processes to re-boot the preloaded firmware cleanly (verified across back-to-back
   `m4anetest` runs).

Public API (`include/bsp/bsp_ane.h`): `bsp_ane_init()`, `bsp_ane_run()`,
`bsp_ane_program()`, `bsp_ane_shutdown()`, `bsp_ane_last_stage()`.

Built-in validated programs: `Square` (pointwise), `ConvRelu` (C64 1x1 FP16 conv
with fused ReLU and external weights), `MaxPool` (C16 2x2 stride 2).

## Test app (`system/bin/m4anetest.c`)

Run from EwokOS: `/bin/m4anetest [iters] [a|s|c|p]`.

Sample results on the M4 Mac mini (J773g, EwokOS, 100 iterations each, with the
idle desktop `g2dd`/`cube` processes stopped so the single EwokOS core is not
contended):

```
square: iters=100 avg=134.4us fw=2.1us match=4096/8192 out=3400 3c00 4080 4400
conv:   iters=100 avg=139.8us fw=6.0us out0=5400 host=30.00 GFLOPS fw=699.05 GFLOPS
pool:   iters=100 avg=128.8us fw=1.1us out=3c00 4000 3c00 4000
```

`ConvRelu` performs `64 × 512 × 64` FP16 MACs = 4,194,304 FLOP per submission.

## Comparison with Apple public figures

Apple advertises 38 TOPS for the M4 Neural Engine (INT8, 16 cores). The validated
FP16 C64 1x1 task used here is only ~4.2 MFLOP, and even at the measured 6.0 µs
firmware execution time it reaches ~0.70 TFLOPS; the host-side synchronous submit
path is ~140 µs/job (~30 GFLOPS) once CPU contention from the desktop GPU daemon is
removed. The gap is dominated by:

- the built-in validated task is far too small to saturate 16 cores (setup and
  mailbox round-trip dominate; a single hardware task needs a large tile/channel
  workload to approach the 19 TOPS FP16 / 38 TOPS INT8 public ceiling);
- per-job synchronous host submission and the non-cacheable tensor/DMA copy path.

Next steps for reaching peak: add a larger native task descriptor (larger spatial /
channel tiling with corresponding resource spans) and batch/pipeline multiple
submissions on `DATA_CHAIN_H2T`; keep the driver's resource/I/O metadata generic so
custom programs can be supplied without changing the transport layer.
