/*
 * Codec 2 decoder for the two rates of M17, 3200 and 1600 bit/s.
 * Copyright (C) 2009-2012 David Rowe (codec2, LGPL 2.1), 2026 yung-megafone
 * SPDX-License-Identifier: LGPL-2.1-only
 */
#ifndef CODEC2_DEC_H
#define CODEC2_DEC_H

#include <stdint.h>

#define CODEC2_N 80 /* samples in 10 ms */

typedef struct {
    float w0;     /* pitch, in steps of 8000 / 512 Hz */
    float energy;
    int voiced;
} codec2_frame;

typedef struct {
    codec2_frame before;
    float lsp[10]; /* Hz */
    float phase;   /* of the fundamental, in turns */
    float background;
    uint32_t random;
    float tail[CODEC2_N];
} codec2_decoder;

void codec2_dec_init(codec2_decoder *d);
/* 8 bytes to 160 samples */
void codec2_dec_3200(codec2_decoder *d, const uint8_t *in, int16_t *out);
/* 8 bytes to 320 samples */
void codec2_dec_1600(codec2_decoder *d, const uint8_t *in, int16_t *out);

#endif
