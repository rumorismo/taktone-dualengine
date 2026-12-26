# Taktone Dual Engine (CPU2 Rack)

**A dual-engine Digitone MK1 / Taktone experiment.** This repository contains source, engineering notes and tests only. It bundles **zero firmware**: no Elektron OS image, flashable SysEx, `.elemod`, or prebuilt executable is included.

> **Hardware status: hardware-tested: candidate / YMMV.** This is an experimental community project, not an Elektron product. Back up projects and understand the recovery procedure before testing any separately built firmware.

## What it is

CPU2 Rack moves the audio engine to the Digitone MK1's second ColdFire CPU while CPU1 hosts the Taktone/Elektron integration and extended interface. The design describes **19 synth engines**, **11 FX pedals**, a **3-bus routing** model, Virus-style arpeggiator grooves with velocity accents, and KeyScale. A concurrent FX rack and machine-page UI connect the engines to the instrument.

```mermaid
flowchart LR
  HW[Digitone MK1 hardware] --> C1[CPU1: stock Digitakt OS 1.54 + Taktone loader]
  C1 --> UI[Unified-1 UI / machine pages / controls]
  C1 <-->|shared SRAM IPC| C2[CPU2: synth + FX DSP engine]
  C2 --> BUS[3-bus routing + concurrent FX]
  BUS --> OUT[Audio output]
```

The **Unified-1 UI** is the shared control surface for the engines: machine pages expose parameter controls while the secondary processor handles audio DSP. See [`docs/ARCHITECTURE_AND_GUIDE.md`](docs/ARCHITECTURE_AND_GUIDE.md) for implementation details and current caveats.

## Build inputs (not included)

A complete firmware build requires files and tools you provide separately. Do **not** place proprietary OS images or generated firmware in this repository. Supply your own legally obtained stock **Digitakt OS 1.54 `.syx`** and **Digitone OS 1.43 `.syx`**, plus local Taktone, elekloader, SDK/toolchain, and mod source checkouts as appropriate. These inputs are never bundled here.

`build.py` accepts environment overrides; defaults are repository-relative placeholders and sibling tool directories:

| Variable | Default | Purpose |
| --- | --- | --- |
| `CPU2_RACK_ROOT` | repository root | Project source root |
| `STOCK_DT154_SYX` | `inputs/Digitakt_OS1.54.syx` | User-provided stock Digitakt OS image |
| `STOCK_DN143_SYX` | `inputs/Digitone_OS1.43.syx` | User-provided stock Digitone OS image |
| `ELEKLOADER_DIR` / `ELEKLOADER_PY` | `../elekloader` / its local venv Python | User-installed elekloader checkout/runtime |
| `TAKTONE_CORE_DIR` | `../taktone/taktone-core` | User-installed Taktone core checkout |
| `UV_EXE` | `uv` | Local `uv` executable on `PATH` |
| `OUT_FW_DIR` | `build/output` | Local generated output directory |
| `FW_MODS_DIR` / `ST_MODS_DIR` | sibling `telos_elemods` paths | User-provided mod sources |

Never commit those external inputs or generated output. Some integration tests also need user-supplied OS images and tools; they are not self-contained in this source-only export.

## License and attribution

Project-authored files carry their own SPDX notices where present. See [`LICENSE`](LICENSE) and [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md); preserve each component's original license and notices. DIGIWAVE's JX1–JX4 tables originate from a Jomox Alphabase wave file and are included as distributed by upstream `digiwave`; see the attribution and owner decision recorded in [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md).

## Upstream work

See [`docs/UPSTREAM_CONTRIBUTION.md`](docs/UPSTREAM_CONTRIBUTION.md) for the proposed division of upstream contributions to `water-feature/taktone` and `elekloader`, while keeping the CPU2 synth/FX engine in this companion project.
