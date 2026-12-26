# Third-party licenses and attribution

This inventory reflects the staged `third_party/` tree and source-header attribution. Preserve each component's source-level SPDX header and upstream notices. A project folder name is not itself a license grant. The DIGIWAVE JX1–JX4 tables originate from the Jomox Alphabase wave file (64 shapes); upstream `digiwave` distributes these four tables under its `GPL-2.0-or-later` project license. The project owner approved retaining them in this repository on 2026-12-26. This attribution records that project decision and is not a separate statement by Jomox.

| Directory | Component / origin indicated in source | License / attribution handling |
| --- | --- | --- |
| `digi101/` | DH-101 / SH-101-style oscillator; source comments credit the Digi Mono polyBLEP ramp method (`gdeo607/digi1_mods`) | Preserve source attribution; MIT is cited for the referenced Digi Mono method. Verify per-file notices. |
| `digihalo/` | DigiHalo reverb pedal | `GPL-2.0-or-later` SPDX in source. |
| `digihoard/` | DigiHoard echo/looper pedal | `GPL-2.0-or-later` SPDX in source. |
| `digimacro/` | Digi Macro, engines ported from Mutable Instruments Plaits | Plaits/DSP by Emilie Gillet, `github.com/pichenettes/eurorack`, MIT; keep upstream notices and the included MIT notice. |
| `digimono/` | Digi Mono synth; source comments identify `gdeo607/digi1_mods` method | MIT attribution for referenced upstream method; preserve the component's own notices. |
| `digiprism/` | DigiPrism effects pedal | `GPL-2.0-or-later` SPDX in source. |
| `digireel/` | DigiReel time-warp pedal | `GPL-2.0-or-later` SPDX in source. |
| `digistring/` | Karplus-Strong string engine / Digitakt adapter | `MIT` SPDX; source notes the Digitakt Mk1 OS adapter and DigiSophie-derived address/pitch lookup. Preserve DigiSophie MIT attribution. |
| `digiswarm/` | DigiSwarm render engine | `GPL-2.0-or-later` SPDX in source. |
| `digitide/` | DigiTide two-channel pedal | `GPL-2.0-or-later` SPDX in source. |
| `digitriad/` | DigiTriad rhythmic pitch-shifter pedal | `GPL-2.0-or-later` SPDX in source. |
| `digiwave/` | DIGIWAVE PPG-style wavetable machine; 22 fresh tables plus four Jomox Alphabase-derived tables | Source marked `GPL-2.0-or-later`. JX1–JX4 originate from the Jomox Alphabase wave file and are present in upstream `digiwave`; retained here under the project owner's 2026-12-26 distribution decision. |
| `dtfm/` | Digitakt adapter and four-operator Sophie-derived FM engine | `MIT` SPDX; preserve the Schwung Sophie contributors' attribution and all notices. |
| `lyra/` | LYRA-inspired organismic drone engine; source says it is a fresh implementation and contains no SOMA code | `GPL-2.0-or-later` SPDX; attribution to SOMA Laboratory is inspiration only, not a code source. |
| `ob1/` | OB-1 synth/effect engine | `GPL-2.0-or-later` SPDX in source. |
| `sophie/` | Fixed-point adaptation of the Schwung Sophie percussion engine | `MIT` SPDX; preserve the original Sophie contributors' attribution and notices. |
| `tonefx/` | Tone+FX port based on Digital Alchemy DSP RingTone (`github.com/DigiAlchemydsp/RingTone`) | `GPL-2.0-or-later` SPDX. Owner verified RingTone is GPL-2.0 (2026-12-26); credit Digital Alchemy DSP / DigiAlchemydsp/RingTone. |
| `undertone/` | UNDERTONE subharmonic synth, inspired by Moog Subharmonicon and Labyrinth | `GPL-2.0-or-later` SPDX; inspiration does not imply vendor code. |
| `vilnis/` | VILNIS complex oscillator / wavefolder / LPG | Generated tables plus VILNIS source; preserve all source notices and generator provenance. |
| `zibens/` | ZIBENS drum synth | Generated tables plus ZIBENS source; preserve all source notices and generator provenance. |

Generated lookup tables remain subject to the source component's provenance and licensing. This inventory is not a legal determination for files that lack SPDX headers; review such files individually before distribution.
