/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CPU2_RACK_KEYSCALE_STATE_H
#define CPU2_RACK_KEYSCALE_STATE_H

#include <stdint.h>

#define POLY_KEYSCALE_STATE_BYTES 132u
#define POLY_KEYSCALE_STATE_VERSION 1u

void poly_keyscale_reset(void);
uint32_t poly_keyscale_export(void *dst, uint32_t capacity);
int32_t poly_keyscale_import(const void *src, uint32_t length);

#endif
