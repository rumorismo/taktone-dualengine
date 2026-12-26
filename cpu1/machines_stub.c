/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Resident machine-pages descriptors (336 B total in CPU 1 .run!).
 * All 11x7 icons, formatters, OB-1 CM_DRAW graphics, and cm_ui tables live in cpu1_ext @ 0x43500000! */
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "ext_syms.h"

const struct cm_machine mach_sophie = { 7,  "SOPHIE", "SOPHIE", (const void *)EXT_IC_SOPHIE, 3, 7,  CM_UI_TAG, (const void *)EXT_UI_SOPHIE };
const struct cm_machine mach_msin   = { 20, "M-SIN",  "M-SIN",  (const void *)EXT_IC_SIN,    3, 20, CM_UI_TAG, (const void *)EXT_UI_MSIN };
const struct cm_machine mach_mnoi   = { 21, "M-NOIS", "M-NOIS", (const void *)EXT_IC_NOIS,   3, 21, CM_UI_TAG, (const void *)EXT_UI_MNOI };
const struct cm_machine mach_msaw   = { 22, "M-SAW",  "M-SAW",  (const void *)EXT_IC_SAW,    3, 22, CM_UI_TAG, (const void *)EXT_UI_MSAW };
const struct cm_machine mach_mpls   = { 23, "M-PULS", "M-PULS", (const void *)EXT_IC_PULS,   3, 23, CM_UI_TAG, (const void *)EXT_UI_MPLS };
const struct cm_machine mach_mens   = { 24, "M-ENS",  "M-ENS",  (const void *)EXT_IC_ENS,    3, 24, CM_UI_TAG, (const void *)EXT_UI_MENS };
const struct cm_machine mach_mvo    = { 25, "M-VO",   "M-VO",   (const void *)EXT_IC_VO,     3, 25, CM_UI_TAG, (const void *)EXT_UI_MVO };
const struct cm_machine mach_psin   = { 26, "P-SIN",  "P-SIN",  (const void *)EXT_IC_PSIN,   3, 26, CM_UI_TAG, (const void *)EXT_UI_PSIN };
const struct cm_machine mach_macro  = { 27, "MACRO",  "MACRO",  (const void *)EXT_IC_MACR,   3, 27, CM_UI_TAG, (const void *)EXT_UI_MACRO };
const struct cm_machine mach_chrd   = { 28, "M-CHRD", "M-CHRD", (const void *)EXT_IC_CHRD,   3, 28, CM_UI_TAG, (const void *)EXT_UI_CHRD };
const struct cm_machine mach_101    = { 29, "DH-101", "DH-101", (const void *)EXT_IC_101,    3, 29, CM_UI_TAG, (const void *)EXT_UI_101 };
const struct cm_machine mach_ob1    = { 69, "OB-1",   "OB-1",   (const void *)EXT_IC_OB1,    3, 69, CM_UI_TAG, (const void *)EXT_UI_OB1 };
const struct cm_machine mach_string = { 8,  "STRING", "STRG",   (const void *)EXT_IC_STRING, 3, 8,  CM_UI_TAG, (const void *)EXT_UI_STRING };
const struct cm_machine mach_dtfm   = { 9,  "DT-FM",  "DTFM",   (const void *)EXT_IC_DTFM,   3, 9,  CM_UI_TAG, (const void *)EXT_UI_DTFM };
const struct cm_machine mach_dwav   = { 33, "DIGIWAVE","DWAV",  (const void *)EXT_IC_DWAV,   3, 33, CM_UI_TAG, (const void *)EXT_UI_DWAV };
const struct cm_machine mach_zibn   = { 34, "ZIBENS", "ZIBN",   (const void *)EXT_IC_ZIBN,   3, 34, CM_UI_TAG, (const void *)EXT_UI_ZIBN };
const struct cm_machine mach_undr   = { 35, "UNDERTONE","UNDR", (const void *)EXT_IC_UNDR,   3, 35, CM_UI_TAG, (const void *)EXT_UI_UNDR };
const struct cm_machine mach_vlns   = { 36, "VILNIS", "VLNS",   (const void *)EXT_IC_VLNS,   3, 36, CM_UI_TAG, (const void *)EXT_UI_VLNS };
const struct cm_machine mach_lyra   = { 90, "LYRA",   "LYRA",   (const void *)EXT_IC_LYRA,   3, 90, CM_UI_TAG, (const void *)EXT_UI_LYRA };
