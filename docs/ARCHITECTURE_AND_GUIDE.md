# CPU2-Rack (`RK54` / v2.4) — Architecture & Repeatable Engineering Guide

A complete technical reference for running a **dual-CPU MCF54418 multi-synth, 16-track polyphonic synthesizer, 16-step polyphonic arpeggiator, 4-slot concurrent stereo FX rack, and stackable mute groups** on Elektron Digitone Mk1 hardware running **Taktone (Digitakt Mk1 OS 1.54)**.

> **Core Design Invariant:** 100% of synth, filter, envelope, ARP, and stereo FX audio DSP runs on **CPU 2** (`0%` CPU 1 audio DSP cost). Extended UI, graphics, formatters, and scene sidecars live in **CPU 1 DDR2 (`0x43700000..0x43780000`)** so CPU 1's scarce 128 KiB Top-RAM only holds ~6.2 KiB of tiny stubs and the IPC bridge.

---

## 1. System Overview

```mermaid
flowchart LR
    subgraph CPU1["CPU 1 — Digitakt OS 1.54 + Taktone"]
        direction TB
        RES["Resident Elemod (cpu1/)\nTop-RAM ~6.2 KB .run / 2.5 KB .bss\nboot_ext.s · driver.s · audio.c · midi_router"]
        EXT["Extended UI (cpu1_ext/)\nDDR2 0x43700000..0x43780000\nfx_ui_ext · poly_ui · arp_ui · mute_groups · ui_gfx"]
        SC["taktone-scenes 1.0.1\nDDR2 0x431B8000..0x4357FFFF"]
        RES <-->|"ext_host_api vtable"| EXT
        EXT <-->|"DDR2 state + LED_CACHE"| SC
    end

    subgraph MB["FlexBus Shared SRAM Mailbox"]
        SRAM["CPU1: 0x10000000 / CPU2: 0x00000000\n1,500 Hz Fast Plane + 16×4 B Control Delta Queue"]
    end

    subgraph CPU2["CPU 2 — Bare-Metal MCF54418 @ 0x40020000"]
        direction TB
        KRN["kernel.c (secondary_irq)\nTracks 1-8 Synths (12 engines)"]
        POLY["poly_synth.c + poly_arp.c\nTracks 9-16 8-Voice Poly + Filter ADSR + Overdrive + 16-Step ARP"]
        FX["fx_chain.c — 4-Slot Concurrent Stereo FX Rack\nTone-FX · HALO · PRISM · SWARM · TIDE · TRIAD · REEL · HOARD\nPermanent DDR2 Banks: 0x40100000..0x44100000 (64 MiB)"]
        KRN --> FX
        POLY --> FX
    end

    RES <-->|"PA4 / DTIM0 IRQ + EPORT4"| SRAM
    SRAM <--> KRN
```

---

## 2. Directory & Module Inventory (`<configured-path>`)

| Path | Role |
|---|---|
| `build.py` | End-to-end 6-stage build orchestrator: generates `cpu1_ext/machines_ext.c`, builds & ColdFire-audits `cpu1_ext.bin` & `engine.bin`, emits `cpu1/ext_syms.h`, patches DN 1.43 Section 7, packs `ext_payload.bin`, builds `mp_custom/` + `cpu1/`, links via `elekloader.patch --converter taktone --version RK54`, converts via `taktone-core/patch.py` (`TKDN6`), and asserts all invariants. |
| `build_cpu2.sh` | WSL bash script compiling CPU 2 `engine.elf`/`engine.bin` (`-O2`) with per-pedal SDRAM bank `-D` macros. |
| `common/protocol.h` | Shared CPU 1 ↔ CPU 2 IPC struct definitions (`RACK_TAG = 0x524B3232` `"RK22"`, `SH_OFF_*`, `enum cpu2_engine`, `enum fx_plugin_id`, `D_OP_*` opcodes, `struct rack_req`, `struct fx_status`, `CPU1_EXT_BASE = 0x43700000`, `CPU1_EXT_MAGIC = "UIEX"`). |
| `common/ext_api.h` | `struct ext_host_api` runtime function/data table passed once from `cpu1/ui_stub.c` to `cpu1_ext` so DDR2 UI has zero link-time coupling to Elekloader mod addresses. |
| `cpu1/mod.json` | Elemod v2 manifest (`cpu2-rack` v2.4, `requires: ["core", "machine-pages", "taktone-scenes", "seq-events"]`, 5 patch sites, 12 machine IDs `7, 20..29, 69`, 12 event subscriptions). |
| `cpu1/boot_ext.s` | Hooks OS 1.54 BSS clear at `0x400004B2` (`tkdn6_bss_boot`). Stages `ext_payload.bin` → `0x4B585000`, unpacks `cpu1_ext.bin` → `0x43700000` via `UIEX` trailer, clears `0x4B584000..0x4B585000`, and executes a 3-way split BSS clear preserving both reserved regions. |
| `cpu1/driver.s` | DSPI2/eDMA29 serial boot state machine (`rack_poll`, `ev_tick` order 90), eDMA29 ISR (`0x40000254`), EPORT4 notify ISR (`0x40000110`), and Digitone `SYN2` (wire 20 → key 53) / `ARP` (wire 0 → key 54) button LUT patching after `taktone-scenes` relocates `PANEL_LUT_ORIG`. |
| `cpu1/audio.c` | Zero-DSP audio bridge (`ev_render_voices` order 20, `ev_render_master` order 50) + 64-entry SPSC Control Delta ring (`rack_push_delta`). |
| `cpu1/midi_router.{s,c}` | Unified MIDI Loopback + CPU 2 virtual channel router (replaces `midi-loopback-1.6`), hooking `0x400e0dac` (CC/PB/AT/PC) and `0x400e1002` (Notes). Adds `SETTINGS > MIDI LOOPBACK`. |
| `cpu1/machines.c` | Master source template for all 12 synth `cm_ui`/`cm_ui32` descriptors, 11×7 icons, formatters, and OB-1 `CM_DRAW` graphics (transformed into `cpu1_ext/machines_ext.c` by `build.py`). |
| `cpu1/machines_stub.c` | 336 B resident `struct cm_machine` table pointing into `cpu1_ext` via `ext_syms.h`. |
| `cpu1/ui_stub.c` | Tiny resident trampolines calling fixed `EXT_FN_*` addresses in `cpu1_ext`. |
| `cpu1/ext_syms.h` | Auto-generated symbol table from `build/cpu1_ext.elf`. |
| `cpu1_ext/ext.ld` | Linker script for `cpu1_ext` @ `0x43700000` (512 KiB, `=0x4e714e71` fill, OS 1.54 `PROVIDE()` bindings). |
| `cpu1_ext/ui_gfx.{h,c}` | Wrappers for OS 1.54's exact pre-rendered 73-frame stock knob drawers (`0x4005ffd4`..`0x40061f26`), centered text (`0x400c29f4`), left sidebar w/ track badge + volume bar, full-width FX knob cells, bars, curve plots, headers, and 4-slot chain nodes. |
| `cpu1_ext/fx_ui_ext.c` | Main UI router (`ext_ui_*`), 4-slot FX Rack Views 1–3, direct UART physical LED driver (`ext_set_phys_led`), exact `KeyboardView::isActive` gate, and Core 4.5 ekFS project persistence (`/mods/c2rk_XXX.bin`, magic `"C2R5"`). |
| `cpu1_ext/poly_ui.c` | Tracks 9–16 Poly Synth UI: 3-tab `FUNC+SYN1` picker (`SYNTH`/`MNM`/`PERC`), native stock-style `SYN1` (full params, 2-page on `OB-1`/`DH-101`), `FLTR` (Filter ADSR + `FREQ/RESO/TYPE/ENV`), `AMP` (`ATK/DEC/SUS/REL/OVER/FX/PAN/VOL` + `CRV/POLY`), `FUNC+LFO` Tracks 9–16 Mixer Page, and `taktone-scenes` sidecar (`g_psc[128][4][8]`). |
| `cpu1_ext/arp_ui.c` | Digitone-style 16-step Poly ARP visual editor (View 4). |
| `cpu1_ext/mute_groups.c` | Stackable OR-mask Mute Groups (`G1–G4`) on `T1–T4` inside Mute Mode (`FUNC+BANK`), global `FUNC+T1..T4` lock/hold, `PAGE+T1..T4` `taktone-scenes` enable toggle, and `QuickMuteMenuView::updateLEDs` vtable hook (`0x40184114`). |
| `cpu2/engine.ld` | CPU 2 linker script: code @ `0x40020000` (`<= 0x400BC000`), `.bss` @ `0x400C0000` (`<= 0x400FC000`). |
| `cpu2/secondary.s` | Bare-metal entry `secondary_init` (installs vector `0x40000180`, writes `"RK22"`) and `secondary_irq` (acks DTIM0 `0xFC070003`, calls `render_c`). |
| `cpu2/kernel.c` | 1,500 Hz DSP kernel: checksum check, delta drain, T1–8 synths, `poly_arp`, T9–16 poly mix, `fx_chain_process`, CPU metering, `SH_OFF_DONE_SEQ`, CPU 1 notify (`0x400008D4`). |
| `cpu2/fx_chain.c` | 9-entry `struct fx_plugin` registry with permanent SDRAM banks, lazy chunked zeroing, series/parallel routing, 82% overload guard, and peak meters. |
| `cpu2/poly_synth.c` | 8-voice dynamic poly pool sharing all 12 synth engines + Chamberlin SVF + dedicated Filter ADSR + 5-curve AMP+ Poly ADSR + Overdrive + pan/FX-send. |
| `cpu2/poly_arp.c` | 8-track 16-step polyphonic arpeggiator. |
| `cpu2/wrap_prism.c`, `wrap_swarm.c` | Thin `fx_plugin` adapters for `digiprism` and `digiswarm`. |
| `mp_custom/` | Custom 3-tab `machine-pages 1.12` (`< CPU2 >` \| `< SRC >` \| `< FLTR >`). |
| `third_party/` | 12 synth engines (`sophie`, `digimono`, `ob1`, `digimacro`, `digi101`) + 8 FX engines (`tonefx`, `digihalo`, `digiprism`, `digiswarm`, `digitide`, `digitriad`, `digireel`, `digihoard`). |
| `tests/test_digiemu_tkdn6.py` | Automated dual-CPU DigiEmu (`PR42`) boot + eDMA29 + UI + IPC verification harness. |

---

## 3. Verified Memory Maps

### CPU 1 Top-RAM (`0x47BC0000..0x47BE0494`)
| Region | Range | Size | Notes |
|---|---|---|---|
| All 8 Elekloader mods `.run` | `0x47BC0000..0x47BCF18C` | 61,836 B | `cpu2-rack .run` = 6,200 B |
| All 8 Elekloader mods `.bss` | `0x47BCF18C..0x47BDC51C` | 54,160 B | `cpu2-rack .bss` = 2,464 B |
| **Spare Top-RAM** | `0x47BDC51C..0x47BE0000` | **15,076 B** | `115,996 / 131,072 B` used |
| Taktone `core_ram` | `0x47BE0000..0x47BE0494` | 1,172 B | **Invariant**: `core_ram.start == 0x47BE0000` (`PANEL_BASE` button/LED LUT) |

### CPU 1 Reserved 8 MiB Buddy-Heap DDR2 (`0x4319E6B0..0x4399E6B0`)
Protected by `taktone-scenes`'s `0x4020BED4` 16→8 MiB cap and `cpu1/boot_ext.s`'s 3-way split BSS clear:
| Region | Range | Size | Notes |
|---|---|---|---|
| `taktone-scenes` state | `0x431B8000..0x431BFFFF` | 32 KiB | `HELD` `0x431B8008`, `PAT` `0x431B800C`, `LED_CACHE` `0x431B8100`, `ROW_DIRTY_MAP` `0x431B8140` |
| `taktone-scenes` table | `0x431C0000..0x4357FFFF` | ~3.75 MiB | 128 patterns × 4 scenes × 1 KiB (`"SCN3"`) |
| `rack_diag` page | `0x43584000` (uncached `0x4B584000`) | 4 KiB | Driver status/telemetry |
| `ext_payload` staging | `0x43585000` (uncached `0x4B585000`) | ~450 KiB | S6 (`+0x0000`), `0xAA`+S7+`engine.bin` (`+0x1000`), `cpu1_ext.bin`, `UIEX` trailer |
| **`cpu1_ext` DDR2** | **`0x43700000..0x43780000`** | **512 KiB** | Code + assets + `g_psc` sidecar (~290 KiB free) |

### CPU 2 SDRAM Map (out of 127 MiB)
| Region | Range | Size | Notes |
|---|---|---|---|
| Stock DN 1.43 Sec 7 | `0x40000400..0x40020000` | ~127 KiB | Patched at `0x40000B7A`, `0x40000B80`, `0x400008FA` |
| `engine.bin` | `0x40020000..0x400659D8` | ~285 KiB | Budget `<= 0x400BC000` (624 KiB) |
| `engine.elf` `.bss` | `0x400C0000..0x400CC5C0` | ~50 KiB | Budget `<= 0x400FC000` |
| `FX_HALO` (`PD_BULK`) | `0x40100000..0x40220000` | 1.13 MiB | Pre-zeroed at boot |
| `FX_PRISM` (`DH_BULK`) | `0x40400000..0x40B00000` | 7.0 MiB | Lazy zeroed on first enable |
| `FX_SWARM` (`DC_BULK`) | `0x40C00000..0x42700000` | 27.0 MiB | Lazy zeroed on first enable |
| `FX_TIDE` (`PD_BULK`) | `0x42800000..0x42B64000` | 3.39 MiB | Lazy zeroed on first enable |
| `FX_TRIAD` (`PD_BULK`) | `0x42C00000..0x42C61000` | 388 KiB | Lazy zeroed on first enable |
| `FX_REEL` (`PD_BULK`) | `0x42D00000..0x42F00000` | 2.0 MiB | Lazy zeroed on first enable |
| `FX_HOARD` (`PD_BULK`) | `0x43000000..0x44100000` | 17.0 MiB | Lazy zeroed on first enable |

### Dual-CPU Shared SRAM Mailbox (`0x10000000` CPU 1 / `0x00000000` CPU 2)
| Offset | Size | Name | Direction |
|---|---|---|---|
| `0x000..0x008` | 12 B | `"HOHA"`/`"B0\x00\x01"` + `SH_OFF_TAG` (`"RK22"`) | Bi-dir |
| `0x100..0x107` | 8 B | `SH_OFF_REQ_SEQ`, `SH_OFF_DONE_SEQ` | C1↔C2 |
| `0x108..0x1C7` | 192 B | `req.tracks[8]` (Tracks 1–8 fast plane) | C1→C2 |
| `0x1C8..0x2C7` | 256 B | `req.fx_in[64]` (32 stereo frames) | C1→C2 |
| `0x2C8..0x2DF` | 24 B | `req.fx_hdr` (4-slot rack header + `delta_cnt`) | C1→C2 |
| `0x2E0..0x31F` | 64 B | `req.deltas[16]` (Control Delta Queue, 24k ev/s) | C1→C2 |
| `0x320` | 4 B | `SH_OFF_REQ_SUM` (XOR checksum) | C1→C2 |
| `0x3A0..0x59F` | 512 B | `SH_OFF_VOICE_OUT` (8 × 32 × `int16_t`) | C2→C1 |
| `0x5A0..0x69F` | 256 B | `SH_OFF_FX_OUT` (32 stereo `int32_t`) | C2→C1 |
| `0x6A0..0x6BF` | 32 B | `SH_OFF_STATUS` (`struct fx_status`) | C2→C1 |

---

## 4. Mandatory ColdFire GCC 15.2 Flags & Verified OS 1.54 Pitfalls

Compiler (WSL Ubuntu): `m68k-linux-gnu-gcc` 15.2.0.
```text
-mcpu=54418 -msoft-float -ffreestanding -fno-builtin -fno-common
-fno-pic -fno-pie -fomit-frame-pointer -fwrapv -fno-jump-tables
-fno-fold-mem-offsets -fno-late-combine-instructions
-fno-tree-loop-distribute-patterns   # required in cpu1 & cpu1_ext
```
- **`.text` fill `=0x4e714e71` (`nop`)** in both `ext.ld` and `engine.ld` — default `0x0000` padding fails `audit_added_code.py`.
- **`%d0` vs `%a0` pointer return ABI:** Stock OS 1.54 functions return pointers in **`%d0`**, whereas m68k GCC reads `void *` from **`%a0`**. Always declare stock pointer-returning calls as `uint32_t (*)(...)` and cast to `(void *)(uintptr_t)`.
- **No sticky `g_func_held` in sub-handlers:** Always read `(flags & KF_FUNC) != 0` directly from the event (and keep `KEY_FUNC` tracking at the very top of `ext_ui_key()`).
- **`KeyboardView::isActive` (`0x40028E1A`):** `12KeyboardView` stays permanently mounted in `ctrl` with `cand[21] == 1` even when Keyboard mode is off! Always call `((uint8_t (*)(void *))0x40028e1au)(*(void **)(*(uint8_t **)0x421fab50 + 0xe4))`.
- **`taktone-scenes` `LED_CACHE` (`0x431B8100`):** Write `0xFFFFFFFFu` whenever releasing `T1–T4` LEDs back to `taktone-scenes` so it repaints green immediately.
- **Symmetric key release swallowing:** Always swallow the matching key-up for any key-down consumed at order 30 (ahead of `taktone-scenes` at order 80).
- **Never swallow `REC`/`PLAY`/`STOP` (key IDs `9..11`)** in any overlay.
- **OLED Y-axis is bottom-up:** `y = 0` is the **bottom** row; `y = 63` is the **top** row. Clear a rect with `0` before drawing text, then invert with `-1` (filling with `1` before drawing white text turns the whole box solid black!).

### Verified OS 1.54 Stock Firmware Addresses
| Symbol | Address | Notes |
|---|---|---|
| `FW_DRAW_KNOB_UNI` | `0x4005ffd4` | Standard 73-frame rotary knob `(0, val88, bmp, x, y, 0)` |
| `FW_DRAW_KNOB_ENV` | `0x400609ce` | Bipolar Filter ENV knob |
| `FW_DRAW_KNOB_OVER` | `0x400619b4` | Amp Overdrive knob |
| `FW_DRAW_KNOB_SEND` | `0x40061e82` | Amp FX/DEL Send knob |
| `FW_DRAW_KNOB_PAN` | `0x40061f26` | Amp PAN knob |
| `FW_DRAW_KNOB_VOL` | `0x40060392` | Amp VOL knob |
| `FW_TEXT_CENTER` | `0x400c29f4` | Font `0x401fe44c`, `(bmp, font, cx, y, 1, 0, str)` |
| `FW_MAIN_VIEW_PP` | `0x421fab50` | `MainScreenView*` (`+0xe4` `KeyboardView*`, `+0x184` `QuickMuteMenuView*`) |
| `FW_KB_IS_ACTIVE` | `0x40028e1a` | Exact Chromatic Keyboard active check |
| `FW_IS_KEY_DOWN` | `0x400d399c` | Stock physical key-held query `(key_id)` |
| `14MasterPageView` | RTTI `0x401c41a0` | `FUNC+LFO` Mixer: `+0x15` active, `+0x7c` `vec_begin`, `+0x80` `vec_end`, `+0x90` subpage (`11=COMP, 12=INT 1-8, 13=EXT`) |

---

## 5. Repeatable Extension Recipes

### Recipe A: Build & Automated Dual-CPU Verification
```powershell
# 1. Full build (outputs to <configured-path>
python <configured-path>

# 2. Dual-CPU DigiEmu PR42 verification
<configured-path> `
  <configured-path> `
  --digiemu <configured-path> `
  --report <configured-path> `
  <configured-path>
```
Confirm: `0` ColdFire audit errors, `__ext_bss_end <= 0x43780000`, `conflicts: 0`, `update_syx_bytes <= 2,097,152`, and DigiEmu prints `VERDICT: USER INTERFACE IS LIVE`, `SETTLED`, `tag=0x524b3232 status=4 completed=0 fail_stage=0`, `PASS`.

#### Optional Planet1 boot splash

Use the [DigiCandy v1.0 `planet1-dt.elemod`](https://github.com/DigiAlchemydsp/DigiCandy/blob/main/releases/planet1-dt.elemod)
as a **local image source only**. `make_planet1_splash.py` copies the single bitmap into
elekloader's [Digitakt 1.54 splash format](https://github.com/elekloader/elekloader/blob/main/docs/SPLASH.md),
derived from [DigiSplash](https://github.com/DigiAlchemydsp/DigiSplash). It does not load the
old DigiCandy overlay code or add any key bindings. Keep the artwork and generated firmware
for personal use, as described in [DigiCandy's asset notice](https://github.com/DigiAlchemydsp/DigiCandy/blob/main/NOTICE.md).

```powershell
& '<configured-path> `
  <configured-path> --stock <configured-path> `
  .\planet1-dt.elemod .\planet1-splash-dt-os1.54.elemod
python <configured-path> --splash-elemod .\planet1-splash-dt-os1.54.elemod
```

The current Music source writes the splash candidate to `firmwares\11_OS154_CPU2_Rack_Music_Splash`.
It does not replace the earlier build in `firmwares\10_OS154_CPU2_Rack_Splash`.
Use both the report and the `-install.syx` from the candidate's folder in Recipe A's DigiEmu command.

#### RK54 Music controls

- **KEYSCALE:** On tracks 9–16, use `FUNC + SYN1` → `MIDI` → `KEYSCALE` below `MIDI OUT`.
  One source track supplies pitch offsets; use a distinct MIDI channel for that track. On its
  main page, `FUNC + TRIG 1–8` selects eligible internal targets on tracks 9–16. It does not
  transpose tracks 1–8. The implementation uses the MIDI output path; it does not distinguish
  every physical source of a MIDI message that reaches the same channel.
- **DICE / AUTOPILOT:** Go to the `DCE` master page (`FUNC + LFO`). `YES` rolls a rhythm,
  `NO` restores the programmed rhythm, and AUTOPILOT can evolve the roll during playback.
- **Additional CPU 2 FX:** `DJF`, `G-EQ`, and `SMAX` are compact native implementations, not
  bit-for-bit ports. Load them in one of the four existing `SYN2` slots. Controls for these
  three effects occupy a single slot-edit page. The rack does not take the trig keys.
- **MASHUP:** In the rack overview, hold `FUNC` and push encoder H to enter its dedicated
  performance view. Let it capture history, then hold a length trig `9–14`; add `15` for
  reverse, `16` for half speed, or an effect from `1–8`. `NO` or `STOP` exits. Capture is
  private to CPU 2 and is not part of project saves.
- **Project saves:** Music writes `/mods/c2r6_*.bin` and can read the legacy `/mods/c2rk_*.bin`
  when the new sidecar is absent. Project Link is included; it does not present its own UI.

`--extra FREQSEQ` and `--extra DIGISLICER` are separate evaluation options, not release
variants. Each linked in a size trial but exceeded the existing 2 MiB `.syx` file guard,
and together they exceed the available CPU 1 Top-RAM. Do not send these trial outputs.

### Recipe B: Add a New CPU 2 Synth (Tracks 1–8 + Tracks 9–16 Poly)
1. Add `ENG_NEW` in `common/protocol.h`.
2. Add DSP C source under `third_party/<synth>/` and compile in `build_cpu2.sh`.
3. Add voice union member + `init_slot_engine()` + `render_track()` cases in `cpu2/kernel.c`.
4. Add voice union member + `init_voice_osc()` + `render_voice_osc()` cases in `cpu2/poly_synth.c`.
5. Map machine ID → `ENG_NEW` and pack knobs in `cpu1/audio.c`.
6. Add icon + `cm_ui`/`cm_ui32` descriptor in `cpu1/machines.c`; export in `build.py` `wanted` dict; add to `cpu1/machines_stub.c`, `cpu1/mod.json`, and `ext_ui_init()` in `cpu1_ext/fx_ui_ext.c`.
7. Add to `g_eng_names[]`, `g_pk_tab[]`, `eng_icon()`, `ext_fmt_poly_param()`, and one of the 3 picker tabs (`SYNTH`/`MNM`/`PERC`) in `cpu1_ext/poly_ui.c`.

### Recipe C: Add a New CPU 2 FX Plugin to the 4-Slot Rack
1. Add `FX_NEW` and bump `FX_COUNT` in `common/protocol.h`.
2. Assign a free non-overlapping SDRAM bank above `0x44100000` in `build_cpu2.sh`.
3. Register callbacks (`init`, `reset`, `set_param`, `is_active`, `process`) in `g_plugins[]` in `cpu2/fx_chain.c`.
4. Add its `struct pedal_desc` entry to `g_fx_desc[]` in `cpu1_ext/fx_ui_ext.c`.

---

## 6. Hardware Button & LED Cheatsheet

### Physical LEDs (Digitone Mk1)
| LED | Button | States |
|---|---|---|
| `21` | `SYN2` | Dim White = BYP · Bright White = Open + BYP · Dim Green = FX Active · Bright Green = Open + Active · Blink Red = Fault/Overload |
| `18` | `ADD NOTES / ARP` | Off = Normal · Dim White = Chromatic KB ON · Bright White = ARP Editor Open |
| `41` | *(Small side LED)* | Off = Arp off · Steady Red = Arp ON on active track · Blinking Red = FX Slot FREEZE latched |
| `46–49` | `T1–T4` | Outside Mute: `taktone-scenes` Green (or Blink Purple = locked Mute Group). Inside Mute: Dim Purple = Empty · Bright Purple = Saved/Edit · Cyan = Active · Blink Cyan/Purple = Queued · Blink Purple = Locked |

### Key Combos
- **Global:** `FUNC+SYN2` global FX bypass · `SYN2` FX Rack (`1/3 ↔ 2/3 ↔ 3/3`) · `ARP` tap Chromatic KB (closes Mute Mode) · `ARP` hold / `FUNC+ARP` 16-Step ARP Editor · `FUNC+T1–T4` Lock/Unlock Mute Group · `PAGE+T1–T4` Toggle Scene 1–4 enable/disable.
- **`FUNC + LFO` (Master Mixer):** Cycles `1/4 COMP` → `2/4 INT T1–8` → `3/4 EXT` → **`4/4 T9–16 MIXER`** (encoders A–H set Tracks 9–16 volumes).
- **Tracks 1–8:** `FUNC+SYN1` 3-tab Machine Menu (`LEFT` = `< CPU2 >` 12 synths).
- **Tracks 9–16 (Poly):** `FUNC+SYN1` 3-tab Engine Picker (`SYNTH` \| `MNM` \| `PERC`, `LEFT/RIGHT` tabs, `UP/DOWN`/enc rows, `YES` load, `NO` cancel) · `SYN1` flips `1/2 ↔ 2/2` (`OB-1`/`DH-101`) · `FLTR` = `FATK/FDEC/FSUS/FREL/FREQ/RESO/TYPE/ENV` · `AMP` flips `1/2` (`ATK/DEC/SUS/REL/OVER/FX/PAN/VOL`) ↔ `2/2` (`CRV/POLY`) · Hold `T1–T4` + turn knob = scene-lock poly param.
- **`SYN2` FX Rack:** `LEFT/RIGHT` select Slot 1–4 · `UP/DOWN` cycle View `1/3` / `2/3` / `3/3` · `NO` bypass selected slot · `YES` enable selected slot · `FUNC+NO` close · `ARP` tap Freeze · `FUNC+ARP` rotate order · `TRIG 1–16` keep their normal keyboard/sequencer behavior on all three rack views.
- **Mute Mode (`FUNC+BANK`):** Tap `T1–T4` toggle group (bar-end quantized) · Long press capture current mutes & activate · Hold `T1–T4` + `TRIG 1–16` edit membership (`PLAY` clears) · `YES+T1–T4` capture mutes · `FUNC+T1–T4` lock/unlock group.
