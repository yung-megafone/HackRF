/*
 * Codec 2 decoder for the two rates of M17, 3200 and 1600 bit/s, for a radio image with little room.
 * After codec2 19e36ba (codec2.c, quantise.c, lsp.c, phase.c, sine.c, declick.c), and sounds the same:
 * tests/test_m17.py compares them. What differs is how it gets there. The filter has 10 coefficients and
 * speech at most 80 harmonics, so summing them up takes no longer than the FFTs. Without those, the code and
 * tables are a tenth of the size.
 * Copyright (C) 2009-2012 David Rowe (codec2, LGPL 2.1), 2026 yung-megafone
 * SPDX-License-Identifier: LGPL-2.1-only
 */
#include "codec2_dec.h"

#include <string.h>

#define ORDER 10
#define GRID 512 /* points around the circle: spectra and harmonics lie on them */
#define HALF (GRID / 2)
#define PI 3.14159265f

static float cosine[GRID];
#define COS(i) cosine[(i) & (GRID - 1)]
#define SIN(i) cosine[((i) - GRID / 4) & (GRID - 1)]

static float square_root(const float x)
{
#ifdef __arm__
    float y;
    __asm__("vsqrt.f32 %0, %1" : "=t"(y) : "t"(x));
    return y;
#else
    return __builtin_sqrtf(x);
#endif
}

/* of a phase in turns, 0 or more */
static void cos_sin(const float turns, float *c, float *s)
{
    const float x = turns * GRID;
    const int i = (int)(x + 0.5f);
    const float d = (x - (float)i) * (2 * PI / GRID), e = 1 - d * d / 2;
    *c = COS(i) * e - SIN(i) * d;
    *s = SIN(i) * e + COS(i) * d;
}

static float log_2(const float x)
{
    uint32_t bits;
    float m;
    memcpy(&bits, &x, 4);
    const int e = (int)(bits >> 23) - 127;
    bits = (bits & 0x7FFFFF) | 0x3F800000;
    memcpy(&m, &bits, 4);
    const float t = (m - 1.41421356f) / (m + 1.41421356f), q = t * t;
    return (float)e + 0.5f + 2.88539008f * t * (1 + q * (1 / 3.0f + q * (1 / 5.0f + q * (1 / 7.0f))));
}

static float exp_2(const float x)
{
    const int n = (int)(x + 1000.5f) - 1000;
    const float f = (x - (float)n) * 0.69314718f;
    float y = 1 + f * (1 + f / 2 * (1 + f / 3 * (1 + f / 4 * (1 + f / 5 * (1 + f / 6)))));
    uint32_t bits;
    memcpy(&bits, &y, 4);
    bits += (uint32_t)n << 23;
    memcpy(&y, &bits, 4);
    return y;
}
#define FROM_DB (0.33219281f) /* log2(10) / 10 */

void codec2_dec_init(codec2_decoder *d)
{
    for (int i = 0; i <= GRID / 8; i++) { /* the rest by symmetry */
        const float x = 2 * PI / GRID * (float)i, q = x * x;
        const float c = 1 - q / 2 * (1 - q / 12 * (1 - q / 30 * (1 - q / 56)));
        const float s = x * (1 - q / 6 * (1 - q / 20 * (1 - q / 42)));
        COS(i) = COS(-i) = c, COS(HALF + i) = COS(HALF - i) = -c;
        SIN(i) = SIN(HALF - i) = s, SIN(-i) = SIN(HALF + i) = -s;
    }
    memset(d, 0, sizeof *d);
    d->before.w0 = GRID / 160.0f;
    d->before.energy = 1;
    for (int i = 0; i < ORDER; i++) d->lsp[i] = (float)i * 4000 / (ORDER + 1);
    d->random = 1;
}

static int bits(const uint8_t *in, int *at, const int n)
{
    int gray = 0, value = 0;
    for (int i = 0; i < n; i++, ++*at) {
        gray ^= in[*at >> 3] >> (7 - (*at & 7)) & 1; /* Gray code: each bit says whether it changes */
        value = value << 1 | gray;
    }
    return value;
}

static float random_turns(codec2_decoder *d)
{
    d->random = d->random * 1103515245 + 12345;
    return (float)(d->random >> 16 & 0x7FFF) / 32767;
}

/* Line spectral pairs to the coefficients of the filter A. */
static void filter_of(const float *lsp, float *a)
{
    float p[ORDER + 2] = {1}, q[ORDER + 2] = {1}; /* products of 1 - 2 cos(w) z^-1 + z^-2 */
    for (int i = 0; i < ORDER; i++) {
        float *r = i & 1 ? q : p, c, s;
        cos_sin(lsp[i] / 8000, &c, &s);
        for (int k = (i | 1) + 1; k > 0; k--) r[k] += -2 * c * r[k - 1] + (k > 1 ? r[k - 2] : 0);
    }
    a[0] = 1;
    for (int k = 1; k <= ORDER; k++) a[k] = 0.5f * (p[k] + p[k - 1] + q[k] - q[k - 1]);
}

/* 10 ms of speech */
static void synthesize(codec2_decoder *d, const codec2_frame *f, const float *lsp, int16_t *out)
{
    static float power[HALF], real[HALF + 1], imag[HALF + 1];
    float a[ORDER + 1], b[ORDER + 1], g = 1;
    filter_of(lsp, a);
    for (int k = 0; k <= ORDER; k++, g *= 0.5f) b[k] = a[k] * g;

    /* The spectrum is 1 / A. The postfilter deepens its valleys, by what b, a flatter A, makes of it. */
    float before = 1e-4f, after = 1e-4f;
    for (int i = 0; i <= HALF; i++) {
        float ar = 1, ai = 0, br = 1, bi = 0;
        for (int k = 1, at = i; k <= ORDER; k++, at += i) {
            const float c = COS(at), s = SIN(at);
            ar += a[k] * c, ai -= a[k] * s;
            br += b[k] * c, bi -= b[k] * s;
        }
        real[i] = ar, imag[i] = ai;
        if (i == HALF) break;
        const float p = 1 / (ar * ar + ai * ai + 1e-6f);
        before += p;
        power[i] = p * exp_2(0.2f * log_2((br * br + bi * bi) * p + 1e-20f));
        after += power[i];
    }
    const float gain = before / after * f->energy;

    /* Amplitudes of the harmonics */
    const int harmonics = (int)((HALF - 0.001f) / f->w0); /* 79 at the lowest pitch, not 80, as codec2 rounds it */
    float amplitude[HALF * 160 / GRID + 1], sum = 1e-12f;
    for (int m = 1; m <= harmonics; m++) {
        int from = (int)(((float)m - 0.5f) * f->w0 + 0.5f), to = (int)(((float)m + 0.5f) * f->w0 + 0.5f);
        float e = 0;
        for (; from < to && from < HALF; from++) e += from < HALF / 4 ? power[from] * 1.96f : power[from];
        amplitude[m] = square_root(e * gain);
        if (m == 1 && f->w0 < 9.6f) amplitude[m] *= 0.032f; /* under 150 Hz */
        sum += amplitude[m] * amplitude[m];
    }

    /* Voiced sounds do not go below the background noise: there the harmonics get random phases. */
    const float level = log_2(sum / (float)harmonics) / FROM_DB;
    if (level < 40 && !f->voiced) d->background = d->background * 0.9f + level * 0.1f;
    const float floor = exp_2((d->background + 6) / 2 * FROM_DB);

    d->phase += f->w0 * CODEC2_N / GRID;
    d->phase -= (float)(int)d->phase;

    float even[CODEC2_N + 1] = {0}, odd[CODEC2_N + 1] = {0};
    for (int m = 1; m <= harmonics; m++) {
        int at = (int)((float)m * f->w0 + 0.5f);
        float c, s;
        if (f->voiced && amplitude[m] < floor) {
            cos_sin(random_turns(d), &c, &s);
        } else {
            float t = f->voiced ? d->phase * (float)m : random_turns(d);
            t -= (float)(int)t;
            float ec, es;
            cos_sin(t, &ec, &es);
            /* The filter 1 / A turns the phase the other way than A. */
            const float hr = real[at], hi = -imag[at];
            const float r = 1 / square_root(hr * hr + hi * hi + 1e-20f);
            c = (hr * ec - hi * es) * r, s = (hi * ec + hr * es) * r;
        }
        c *= 2 * amplitude[m], s *= 2 * amplitude[m];
        if (at > HALF - 1) at = HALF - 1;
        for (int t = 0, i = 0; t <= CODEC2_N; t++, i += at) {
            even[t] += c * COS(i);
            odd[t] -= s * SIN(i);
        }
    }

    /* Fades over from the frame before to this one. */
    float sound[CODEC2_N], peak = 0;
    for (int i = 0; i < CODEC2_N; i++) {
        const int t = CODEC2_N - 1 - i; /* before the middle of the frame */
        sound[i] = d->tail[i] + (even[t] - odd[t]) * (float)i / CODEC2_N;
        d->tail[i] = (even[i + 1] + odd[i + 1]) * (float)(CODEC2_N - i) / CODEC2_N;
        if (sound[i] > peak) peak = sound[i];
    }
    const float over = peak / 30000, turn_down = over > 1 ? 1 / (over * over) : 1; /* bit errors can be loud */
    for (int i = 0; i < CODEC2_N; i++) {
        const float x = sound[i] * turn_down;
        out[i] = (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);
    }
}

static void read_pitch_energy(const uint8_t *in, int *at, codec2_frame *f)
{
    f->w0 = GRID / 160.0f * (1 + 7 / 128.0f * (float)bits(in, at, 7));
    f->energy = exp_2(((float)bits(in, at, 5) * (50 / 32.0f) - 10) * FROM_DB);
}

/* A frame that only its voicing was sent of */
static void between(codec2_frame *f, const codec2_frame *a, const codec2_frame *b)
{
    f->voiced = f->voiced && (a->voiced || b->voiced);
    f->w0 = !f->voiced ? GRID / 160.0f : !a->voiced ? b->w0 : !b->voiced ? a->w0 : 0.5f * (a->w0 + b->w0);
    f->energy = square_root(a->energy * b->energy);
}

/* The frames of a block; its line spectral pairs belong to the last one. */
static void play(codec2_decoder *d, codec2_frame *f, const int frames, const float *lsp, int16_t *out)
{
    for (int i = 0; i < frames; i += 2) between(&f[i], i ? &f[i - 1] : &d->before, &f[i + 1]);
    for (int i = 0; i < frames; i++, out += CODEC2_N) {
        float now[ORDER];
        const float w = (float)(i + 1) / (float)frames;
        for (int k = 0; k < ORDER; k++) now[k] = (1 - w) * d->lsp[k] + w * lsp[k];
        synthesize(d, &f[i], now, out);
    }
    d->before = f[frames - 1];
    memcpy(d->lsp, lsp, sizeof d->lsp);
}

void codec2_dec_3200(codec2_decoder *d, const uint8_t *in, int16_t *out)
{
    codec2_frame f[2];
    float lsp[ORDER], sum = 0;
    int at = 0;
    f[0].voiced = bits(in, &at, 1);
    f[1].voiced = bits(in, &at, 1);
    read_pitch_energy(in, &at, &f[1]);
    for (int i = 0; i < ORDER; i++) {
        /* Differences in steps of 25 Hz; the 4th to 6th have steps of 50 above 200 */
        const int v = bits(in, &at, 5) + 1;
        sum += (float)(25 * (i >= 3 && i <= 5 && v > 8 ? 2 * v - 8 : v));
        lsp[i] = sum;
    }
    play(d, f, 2, lsp, out);
}

void codec2_dec_1600(codec2_decoder *d, const uint8_t *in, int16_t *out)
{
    /* First value and step in 25 Hz, number of bits */
    static const uint8_t book[ORDER][3] = {{9, 1, 4}, {13, 1, 4}, {20, 2, 4}, {28, 4, 4}, {38, 4, 4},
                                           {44, 4, 4}, {60, 4, 4}, {92, 4, 3}, {100, 4, 3}, {116, 8, 2}};
    codec2_frame f[4];
    float lsp[ORDER];
    int at = 0;
    for (int i = 0; i < 4; i += 2) {
        f[i].voiced = bits(in, &at, 1);
        f[i + 1].voiced = bits(in, &at, 1);
        read_pitch_energy(in, &at, &f[i + 1]);
    }
    for (int i = 0; i < ORDER; i++) lsp[i] = (float)(25 * (book[i][0] + book[i][1] * bits(in, &at, book[i][2])));

    /* They have to rise, and not be too close. */
    for (int i = 1; i < ORDER; i++) {
        if (lsp[i] < lsp[i - 1]) {
            const float low = lsp[i];
            lsp[i] = lsp[i - 1] + 400 / PI;
            lsp[i - 1] = low - 400 / PI;
            i = 1;
        }
    }
    for (int i = 1; i < ORDER; i++) {
        const float least = lsp[i - 1] + (i < 4 ? 50 : 100);
        if (lsp[i] < least) lsp[i] = least;
    }
    play(d, f, 4, lsp, out);
}
