# Adreno630

Official-path kernel backend incubation for the Adreno 630 in the Xiaomi Mi 8
(`dipper`, SDM845).

## Current milestone

This tree starts the migration away from the board-local `A630GpuProbe.c`
prototype without enabling a runtime GPU service yet. It currently provides:

- the hardware identities already qualified on Mi 8: `0x06030001`, GPU stream
  0/context 2, GMU stream 5/context 1, MMIO windows, GMU log/HFI IOVAs;
- the pinned GMU, SQE, ZAP MDT and ZAP B02 image sizes and FNV-1a identities;
- a profile validator that rejects conflicting windows, streams and firmware;
- a bounds-checked MMIO adapter for GCC, GPU, GPUCC, GMU, SMMU and the two PDC
  apertures;
- a board clock/power reserve adapter that verifies the qualified GCC/GPUCC
  path, selects the 200 MHz GMU clock, proves its always-on counter advances,
  and restores every changed board bit on failure or quiesce;
- a legacy GMU qualification path that loads the complete 32 KiB image into
  ITCM, writes all 15 pinned boot registers with readback, and restores every
  changed word while CM3 remains in reset;
- a legacy GX rail adapter that follows Linux `a6xx_gmu_fw_start()` ordering:
  after CM3 firmware init it selects the qualified `gfx.lvl` index 3 and
  `mx.lvl` index 3 votes, requests BOOT_SLUMBER, validates the GX GDSCR alias,
  enables SPTPRAC and waits for the qualified `0x28` state. Teardown retains,
  disables SPTPRAC, requests slumber and requires RPMH power state `0x0f` plus
  GPUCC GX collapse before restoring the saved control words;
- a legacy A630 HFI v1 start adapter that owns the prepared command/response
  queues and performs the pinned `INIT`, `FW_VERSION`, fixed-layout
  `PERF_TABLE`, `BW_TABLE`, `TEST` order with one matching ACK per command.
  Stale ACKs and firmware error messages are consumed without losing the live
  request; malformed queues, ACK errors and timeouts poison the session while
  leaving queue memory retained for the caller's GMU shutdown;
- an A630 GPU-stream SMMU adapter over the pinned shared `ArmSmmu4K` component:
  it builds inactive native-4K tables, requires the exact GPU SMR slot 1 / SID
  0 / context bank 2 route to be faulting, programs and attaches that one
  route, observes it, and faults the stream before disabling the bank;
- a lifecycle bridge that runs the real board reserve and GMU qualification
  gates, CM3 firmware init, GX/SPTPRAC power, HFI control start, the complete
  legacy HFI v1 handshake and only then the exact GPU-stream SMMU sequence.
  Shutdown runs SMMU teardown, GX/SPTPRAC power-off and CM3 reset before board
  quiesce; a GX or HFI failure prevents the SMMU from starting. Once the SMMU
  context is touched, its tables remain owned and cannot be recycled by the
  lifecycle;
- the fixed board/core bring-up ordering and failure cleanup.

The board, GMU, HFI and SMMU adapters are not wired into the runtime probe yet.
The host tests use a software GMU peer, SMMU register peer and table allocator
fixture; they do not prove real firmware execution, cache coherency, power,
fault delivery or translation. No kernel registration, GPU-stream SMMU
activation, command submission or user client is enabled by this milestone.

## Official integration target

```text
Metal
  -> AdrenoMetal / metal2vulkan / Turnip
  -> NativeAdreno user-client ABI
  -> Adreno630 backend
  -> shared ArmSmmu4K, AdrenoPM4 and VM/ring/submit components
  -> A630 GPU
```

The A630 GMU/HFI path is legacy and cannot be substituted with the A740 modern
GMU implementation. The next stage moves the qualified probe operations behind
the board callbacks and replaces the current private page-table and user-client
implementations with the official shared components.

## Host verification

```sh
drivers/Adreno630/tests/run-host-tests.sh
```

Hardware observations and generated images are not source inputs. Vendor
firmware remains outside Git and is checked by identity before use.
