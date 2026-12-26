# Upstream contribution roadmap

Keep this repository a companion implementation: upstream small, reusable platform primitives; keep the CPU2 synth and FX engine here. Do not copy upstream frameworks wholesale.

## `water-feature/taktone`: small CPU1/core PR

Propose a narrowly scoped core contribution for the **TKDN6 secondary-CPU loader** and **DSPI2/eDMA29 boot pipe**. Document image format, memory ownership/address ranges, reset and timeout/failure behavior, and provide emulator/build evidence. Keep Digitone-specific SYN2/ARP panel and LED mapping as a separate concise documentation proposal so hardware mapping can be reviewed independently.

## `elekloader` / machine-pages: hooks and reusable UI

1. Submit the OS 1.54 pre-sum 10-channel mixer hook at **`0x40071f76`** as an isolated, version-guarded patch with audit evidence.
2. Propose reusable `ui_gfx` helpers behind a small documented API.
3. Submit standalone synth/utility `.elemod` candidates (for example KeyScale or DigiArp) separately, with manifests, RAM/patch-site accounting, and conflict tests.

## Keep this project distinct

The full CPU2 synth + FX engine, IPC protocol and engine integration remain in `taktone-dualengine`. Link to accepted upstream changes and consume upstream loader/UI primitives rather than maintaining duplicate frameworks. Review every proposed payload and firmware artifact for licensing; this repository should remain source-only.
