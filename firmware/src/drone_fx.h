/* SPDX-License-Identifier: GPL-3.0-only */
/* The space every engine plays into: a dark filter, then a reverb that can be huge and stand still.
 *
 *   fx_set(space, dark, freeze, size)   main loop:
 *       space   0..FX_NSPACE-1: 0 dry, then a tail of 1.5 s .. 60 minutes, the last: for ever
 *       dark    0..FX_NDARK-1: 0 open, then a lowpass from 12 kHz down to 80 Hz
 *       freeze  the tail as it is now stays, what is played goes to a second tank
 *       size    0..FX_NSIZE-1: the loop from 0.7 s to 1.7 s (the tail keeps its length: the tables allow for it)
 *   fx_process(out, n)            audio ISR: out holds the dry L and R; on return with the space added
 *
 * The reverb is the Griesinger loop of Dattorro's "Effect Design, Part 1" (JAES 1997) with the allpass lengths of
 * Mutable Instruments Clouds (Emilie Gillet, MIT), written anew in integers: four input allpasses, then two
 * branches of two allpasses and a delay, each feeding the other. It runs at half the sample rate (22.05 kHz) on
 * 16-bit lines. The two delays are 16384 samples each and read where SIZE says, gliding there (the tail bends
 * while it moves). Two tanks (see FREEZE) of 82 KB each in the pool. Needs sine() (dinghy.c).
 * The tables: tools/gen_drone_fx.py. */
#pragma once

#if defined(DINGHY_HOST) && defined(__APPLE__)  /* (Mach-O wants "segment,section"; the host needs no pool) */
#define FX_POOL
#else
#define FX_POOL __attribute__((section(".pool")))
#endif

/* SPACE 1..16: a tail of 1.5 s .. 90 s (-60 dB); 17..21: 3, 6, 12, 25, 60 minutes; 22: for ever (as FREEZE: nothing
 * new goes in). KRT[size]: the gain each half of the loop keeps, Q15 = 10^(-3 * half loop / T60). GIN: the input,
 * Q15 = sqrt(1 - krt^2): a long tail fills as slowly as it fades and ends no louder than a short one. DAMPS: the
 * loop's lowpass step, Q15 (0.79 = about 5.6 kHz); it opens for the tails of minutes, which it would cut short.
 * WET is Q14, DRY Q15. FX_T60_DS: the tail in 1/10 s (65535: for ever). LEN1/2: the two delays for each SIZE.
 * DARK 1..15: two one-pole lowpasses at 12 kHz .. 80 Hz; the step, Q15 = 1 - exp(-2 pi fc / 44100). */
/* GENERATED >>> */
#define FX_NSPACE 23u
#define FX_NSIZE 8u
static const uint16_t FX_T60_DS[FX_NSPACE] = {0, 15, 20, 26, 34, 45, 59, 77, 101, 133, 175, 230, 302, 397, 521,
    685, 900, 1800, 3600, 7200, 15000, 36000, 65535};
static const uint16_t FX_KRT[FX_NSIZE][FX_NSPACE] = {
    {0, 6521, 9590, 12861, 16080, 19061, 21695, 23941, 25805, 27320, 28533, 29492, 30243, 30828, 31281, 31630, 31898, 32330, 32548, 32658, 32715, 32746, 32764},
    {0, 5455, 8372, 11598, 14864, 17953, 20728, 23124, 25132, 26776, 28100, 29150, 29977, 30621, 31121, 31506, 31803, 32282, 32524, 32646, 32709, 32744, 32764},
    {0, 4395, 7102, 10233, 13513, 16697, 19615, 22173, 24341, 26133, 27584, 28742, 29657, 30372, 30928, 31358, 31689, 32224, 32495, 32631, 32702, 32741, 32764},
    {0, 3384, 5820, 8795, 12041, 15294, 18348, 21074, 23417, 25374, 26973, 28256, 29274, 30073, 30696, 31179, 31551, 32154, 32459, 32613, 32694, 32737, 32764},
    {0, 2465, 4573, 7320, 10471, 13752, 16921, 19815, 22345, 24485, 26250, 27678, 28817, 29715, 30417, 30963, 31385, 32069, 32417, 32592, 32683, 32733, 32764},
    {0, 1679, 3415, 5861, 8841, 12089, 15341, 18390, 21111, 23449, 25400, 26993, 28273, 29287, 30083, 30704, 31185, 31967, 32365, 32566, 32671, 32727, 32764},
    {0, 1054, 2396, 4476, 7201, 10342, 13622, 16799, 19706, 22251, 24407, 26186, 27627, 28776, 29683, 30393, 30944, 31843, 32302, 32534, 32656, 32721, 32764},
    {0, 600, 1560, 3228, 5616, 8559, 11794, 15055, 18129, 20882, 23255, 25240, 26864, 28170, 29206, 30020, 30655, 31694, 32226, 32496, 32637, 32713, 32764}};
static const uint16_t FX_GIN[FX_NSIZE][FX_NSPACE] = {
    {0, 32113, 31333, 30139, 28551, 26654, 24557, 22373, 20195, 18093, 16112, 14282, 12614, 11107, 9759, 8561, 7501, 5340, 3791, 2683, 1863, 1201, 0},
    {0, 32311, 31680, 30647, 29203, 27412, 25379, 23217, 21027, 18889, 16856, 14967, 13233, 11666, 10258, 9006, 7894, 5623, 3991, 2825, 1965, 1254, 0},
    {0, 32472, 31989, 31129, 29852, 28195, 26249, 24127, 21938, 19769, 17688, 15737, 13936, 12300, 10826, 9509, 8340, 5946, 4221, 2993, 2079, 1330, 0},
    {0, 32593, 32247, 31566, 30476, 28980, 27149, 25092, 22921, 20734, 18606, 16593, 14723, 13014, 11467, 10080, 8847, 6314, 4489, 3183, 2201, 1425, 0},
    {0, 32675, 32447, 31940, 31050, 29743, 28061, 26098, 23968, 21777, 19613, 17541, 15599, 13812, 12188, 10725, 9419, 6732, 4783, 3392, 2359, 1514, 0},
    {0, 32725, 32590, 32240, 31553, 30456, 28955, 27121, 25061, 22889, 20702, 18577, 16564, 14697, 12991, 11446, 10062, 7201, 5123, 3633, 2519, 1639, 0},
    {0, 32751, 32680, 32461, 31967, 31093, 29802, 28134, 26180, 24055, 21864, 19699, 17621, 15674, 13880, 12248, 10780, 7731, 5507, 3909, 2707, 1754, 0},
    {0, 32763, 32731, 32609, 32283, 31630, 30572, 29105, 27296, 25252, 23086, 20897, 18763, 16739, 14858, 13136, 11576, 8321, 5935, 4213, 2927, 1898, 0}};
static const uint16_t FX_DAMPS[FX_NSPACE] = {26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000,
    26000, 26000, 26000, 26000, 26000, 26000, 26000, 27500, 29000, 30500, 31500, 32300, 32767};
static const uint16_t FX_WET[FX_NSPACE] = {0, 4096, 4642, 5188, 5734, 6281, 6827, 7373, 7919, 8465, 9011, 9557,
    10103, 10650, 11196, 11742, 12288, 14000, 16000, 18000, 20000, 22000, 22000};
static const uint16_t FX_DRY[FX_NSPACE] = {32767, 32256, 31744, 31232, 30720, 30208, 29696, 29184, 28672, 28160,
    27648, 27136, 26624, 26112, 25600, 25088, 24576, 23500, 22500, 21000, 19500, 18000, 16384};
static const uint16_t FX_LEN1[FX_NSIZE] = {3411, 4204, 5182, 6387, 7872, 9703, 11960, 14741};
static const uint16_t FX_LEN2[FX_NSIZE] = {4782, 5698, 6789, 8088, 9637, 11482, 13681, 16300};
static const uint16_t FX_LOOP_MS[FX_NSIZE] = {701, 779, 872, 986, 1124, 1290, 1492, 1737};
#define FX_NDARK 16u
static const uint16_t FX_DARK_HZ[FX_NDARK] = {0, 12000, 8390, 5866, 4101, 2867, 2004, 1401, 980, 685, 479, 335,
    234, 164, 114, 80};
static const uint16_t FX_DARK_C[FX_NDARK] = {32767, 26840, 22852, 18561, 14500, 10989, 8141, 5931, 4269, 3047,
    2161, 1527, 1075, 755, 530, 371};
/* <<< GENERATED */

#define FX_KAP 20480                            /* the allpasses' gain, Q15: 0.625 */
#define FX_DAMP 26000
#define FX_FREEZE_KRT 32764u                    /* frozen: the loop keeps (almost) all; exactly 1 would let rounding noise pile up */
#define FX_DLEN 16384u                          /* the two delays (a power of two: they wrap with a mask) */
#define FX_TANK 40960u                          /* samples a tank owns: 8182 of allpasses (in 8192) and the 2 delays */

typedef struct { int16_t *b; uint32_t n, w; } fx_line_t;
enum { FX_AP1, FX_AP2, FX_AP3, FX_AP4, FX_DAP1A, FX_DAP1B, FX_DAP2A, FX_DAP2B, FX_DEL1, FX_DEL2, FX_NLINE };

/* two tanks: one takes what is played; FREEZE keeps that one as it is and hands the playing to the other, so notes
 * played over a frozen tail still have their space */
typedef struct {
    fx_line_t line[FX_NLINE];
    volatile int32_t krt, gin, damp;            /* the main loop sets these (one 32-bit store each) */
    volatile int32_t len1_t, len2_t;            /* the delays, in 1/256 sample */
    int32_t len1, len2, lp1, lp2;
    uint32_t lfo1, lfo2, still;                 /* still: frames of silence in a row (a silent tank that gets nothing rests) */
} fx_tank_t;
static int16_t fx_mem[2u * FX_TANK] FX_POOL;
#define FX_LINES(B) {{fx_mem + (B), 113, 0}, {fx_mem + (B) + 113, 162, 0}, {fx_mem + (B) + 275, 241, 0}, \
    {fx_mem + (B) + 516, 399, 0}, {fx_mem + (B) + 915, 1653, 0}, {fx_mem + (B) + 2568, 2038, 0}, \
    {fx_mem + (B) + 4606, 1913, 0}, {fx_mem + (B) + 6519, 1663, 0}, {fx_mem + (B) + 8192, FX_DLEN, 0}, \
    {fx_mem + (B) + 8192 + FX_DLEN, FX_DLEN, 0}}
static fx_tank_t fx_tank[2] = {                 /* (set here, not at run time: the audio ISR runs before app_main) */
    {FX_LINES(0), 0, 0, FX_DAMP, 3411 << 8, 4782 << 8, 3411 << 8, 4782 << 8, 0, 0, 0, 0, 0},
    {FX_LINES(FX_TANK), 0, 0, FX_DAMP, 3411 << 8, 4782 << 8, 3411 << 8, 4782 << 8, 0, 0, 0x40000000u, 0x90000000u, 0}};
static uint32_t fx_live, fx_frozen, fx_started;             /* the tank that is played into; FREEZE is on (the other tank holds) */

static volatile int32_t fx_t_wet, fx_t_dry = 32767, fx_t_dark = 32767;   /* what the ISR glides to */
static int32_t fx_wet, fx_dry = 32767, fx_dark = 32767;
static int32_t fx_dc[2], fx_d1[2], fx_d2[2], fx_send[2], fx_hold[2], fx_l, fx_r;
/* early reflections: the first tenth of a second of a room, left and right apart, so the space starts at the note
 * and not behind it (22.05 kHz; each side hears five taps, two of them from the other side) */
#define FX_ERN 4096u
static int16_t fx_er[2][FX_ERN] FX_POOL;
static uint32_t fx_erw;
static const uint16_t FX_ER_T[2][5] = {{287, 639, 1036, 1565, 2139}, {375, 683, 1169, 1477, 2271}};   /* 13..103 ms */
static const uint8_t FX_ER_S[2][5] = {{0, 0, 0, 0, 0}, {1, 1, 1, 1, 1}};                               /* from which side */
static const int16_t FX_ER_G[5] = {11469, 9175, 7537, 5898, 4588};                                    /* 0.35 .. 0.14 */
static uint32_t fx_phase;
/* a second way in, past the dry sound: only into the tanks (not the early reflections: four times
 * a grain there is a slap, not a space). GRANUM's sparse
 * grains go here as well: the tanks' input is set for a held note, and a 10 ms grain every quarter second left its
 * tail 20 dB under itself, as good as dry. A block of it; emptied as it is taken */
#define FX_AUXN 256u
static int32_t fx_aux[2u * FX_AUXN], fx_ax1[2], fx_ax2[2], fx_as[2], fx_ah[2];

static void fx_set(uint32_t space, uint32_t dark, uint32_t freeze, uint32_t size)
{
    fx_tank_t *live, *other;
    if (space >= FX_NSPACE) space = FX_NSPACE - 1u;
    if (dark >= FX_NDARK) dark = FX_NDARK - 1u;
    if (size >= FX_NSIZE) size = FX_NSIZE - 1u;
    fx_t_dark = FX_DARK_C[dark];
    fx_t_wet = FX_WET[space];
    fx_t_dry = FX_DRY[space];
    freeze = freeze != 0;
    if (freeze && !fx_frozen) fx_live ^= 1u;    /* FREEZE pressed: the tank played into so far holds, the other takes over */
    fx_frozen = freeze;
    live = &fx_tank[fx_live]; other = &fx_tank[fx_live ^ 1u];
    other->gin = 0;                             /* the other: frozen (nothing in, nothing lost), or left to fade */
    other->damp = freeze ? 32767 : FX_DAMPS[space];
    other->krt = freeze ? (int32_t)FX_FREEZE_KRT : FX_KRT[size][space];
    live->krt = FX_KRT[size][space]; live->damp = FX_DAMPS[space]; live->gin = FX_GIN[size][space];
    live->len1_t = other->len1_t = (int32_t)FX_LEN1[size] << 8;
    live->len2_t = other->len2_t = (int32_t)FX_LEN2[size] << 8;
    if (!fx_started) {                          /* the first call (the tanks are empty): the size as it is, no glide to it */
        fx_started = 1;
        live->len1 = other->len1 = live->len1_t;
        live->len2 = other->len2 = live->len2_t;
    }
}

static inline int32_t fx_sat16(int32_t v) { return v > 32767 ? 32767 : v < -32767 ? -32767 : v; }
static inline int32_t fx_q15(int32_t a, int32_t b) { return (a * b + 16384) >> 15; }   /* (|a * b| must stay under 2^31) */

static inline int32_t fx_allpass(fx_line_t *d, int32_t in)
{
    int32_t r = d->b[d->w], w = fx_sat16(in + fx_q15(r, FX_KAP));
    d->b[d->w] = (int16_t)w;
    if (++d->w >= d->n) d->w = 0;
    return r - fx_q15(w, FX_KAP);
}
static inline void fx_write(fx_line_t *d, int32_t v)
{
    d->b[d->w] = (int16_t)v;
    d->w = (d->w + 1u) & (FX_DLEN - 1u);
}
static inline int32_t fx_tap(const fx_line_t *d, int32_t dq)   /* a delay line, dq / 256 samples ago (1 .. FX_DLEN - 2) */
{
    uint32_t i0 = (d->w - (uint32_t)(dq >> 8)) & (FX_DLEN - 1u), i1 = (i0 - 1u) & (FX_DLEN - 1u);
    int32_t a = d->b[i0], b = d->b[i1];
    return a + (((b - a) * (dq & 255) + 128) >> 8);   /* (rounded: a bias here would pile up in a frozen loop) */
}
static inline int32_t fx_glide(int32_t cur, int32_t to)   /* SIZE moves an eighth of a sample a frame: the tail bends, no click */
{
    int32_t d = to - cur;
    return cur + (d > 32 ? 32 : d < -32 ? -32 : d);
}
/* one frame at 22.05 kHz; adds to *l, *r. in: the two sides' sum, through the diffusers into both halves of the loop;
 * sd: their difference, straight into one half and out of the other, so what is played left sounds from the left.
 * Out: each side its half of the loop and two more taps (one from the other half): three times as dense */
static void fx_tick(fx_tank_t *t, int32_t in, int32_t sd, int32_t *l, int32_t *r)
{
    int32_t krt = t->krt, damp = t->damp, gin = t->gin, x, a, b, r1, r2;
    fx_line_t *ln = t->line;
    if (!gin && t->still > 44100u) return;      /* 2 s of silence and nothing coming: rests */
    t->lfo1 += 25322u;                          /* 0.13 Hz and 0.19 Hz: the tail never stands still */
    t->lfo2 += 37009u;
    t->len1 = fx_glide(t->len1, t->len1_t);
    t->len2 = fx_glide(t->len2, t->len2_t);
    r1 = fx_tap(&ln[FX_DEL1], t->len1 + ((sine(t->lfo1) * 12) >> 7));
    r2 = fx_tap(&ln[FX_DEL2], t->len2 + ((sine(t->lfo2) * 12) >> 7));
    x = fx_q15(fx_sat16(in), gin);
    sd = fx_q15(fx_sat16(sd), gin);
    x = fx_allpass(&ln[FX_AP1], x);
    x = fx_allpass(&ln[FX_AP2], x);
    x = fx_allpass(&ln[FX_AP3], x);
    x = fx_allpass(&ln[FX_AP4], x);
    a = x + sd + fx_q15(r2, krt);
    a = fx_allpass(&ln[FX_DAP1A], a);
    a = fx_sat16(fx_allpass(&ln[FX_DAP1B], a));
    t->lp1 += fx_q15(a - t->lp1, damp);
    fx_write(&ln[FX_DEL1], t->lp1);
    b = x - sd + fx_q15(r1, krt);
    b = fx_allpass(&ln[FX_DAP2A], b);
    b = fx_sat16(fx_allpass(&ln[FX_DAP2B], b));
    t->lp2 += fx_q15(b - t->lp2, damp);
    fx_write(&ln[FX_DEL2], t->lp2);
    t->still = (t->lp1 > 8 || t->lp1 < -8 || t->lp2 > 8 || t->lp2 < -8 || x > 8 || x < -8 || sd > 8 || sd < -8) ? 0 : t->still + 1u;   /* (rounding leaves a few LSB of DC) */
    *l += fx_q15(t->lp1 + fx_tap(&ln[FX_DEL2], (t->len2 >> 3) * 3) - fx_tap(&ln[FX_DEL1], (t->len1 >> 3) * 5), 19000);   /* (three taps: 0.58 each) */
    *r += fx_q15(t->lp2 + fx_tap(&ln[FX_DEL1], (t->len1 >> 4) * 7) - fx_tap(&ln[FX_DEL2], (t->len2 >> 4) * 11), 19000);
}

#define FX_RES 42600                            /* DARK's resonance, of 32768: 1.3 */
static int32_t fx_ein, fx_eout, fx_ea, fx_eb, fx_mk = 4096, fx_res;
static void fx_process(int32_t *out, uint32_t n)
{
    uint32_t i;
    fx_wet += (fx_t_wet - fx_wet) >> 2;         /* the levels and the filter glide, a block at a time: no clicks */
    fx_dry += (fx_t_dry - fx_dry) >> 2;
    fx_dark += (fx_t_dark - fx_dark) >> 2;
    if (fx_t_dark - fx_dark < 4 && fx_dark - fx_t_dark < 4) fx_dark = fx_t_dark;
    fx_res = (int32_t)(((int64_t)(32767 - fx_dark) * FX_RES) >> 15);   /* (the less the higher: the loop has a sample's delay) */
    fx_ea += ((fx_ein >> 8) - fx_ea) >> 4;      /* DARK takes level with the highs: what went in and what came out, over */
    fx_eb += ((fx_eout >> 8) - fx_eb) >> 4;     /* 0.1 s, and the difference made up, to 12 dB */
    fx_ein = fx_eout = 0;
    {
        int32_t g = fx_eb > 8 && fx_dark < 32767 ? (fx_ea << 12) / fx_eb : 4096;
        g = 4096 + (((g - 4096) * 13) >> 4);    /* (not all of it: the resonance adds some by itself) */
        g = g < 2896 ? 2896 : g > 16384 ? 16384 : g;   /* (or down, to 3 dB: where the resonance sits on the note) */
        fx_mk += (g - fx_mk) >> 3;
    }
    for (i = 0; i < n; i++) {
        int32_t x[2], wl, wr;
        uint32_t c;
        for (c = 0; c < 2u; c++) {
            int32_t v = out[2u * i + c];
            fx_dc[c] += ((v << 8) - fx_dc[c] + 1024) >> 11;   /* no DC into a loop that keeps everything (3.4 Hz; rounded) */
            v -= (fx_dc[c] + 128) >> 8;
            fx_ein += v < 0 ? -v : v;
            if (fx_dark < 32767) {              /* DARK: 12 dB an octave (the state keeps 8 more bits: no dead band down low), */
                int32_t fb = (int32_t)(((int64_t)(fx_d1[c] - fx_d2[c]) * fx_res) >> 15);   /* a little resonant (Q 1.4): what */
                fx_d1[c] += (int32_t)(((int64_t)((v << 8) + fb - fx_d1[c]) * fx_dark) >> 15);   /* is left has an edge */
                fx_d2[c] += (int32_t)(((int64_t)(fx_d1[c] - fx_d2[c]) * fx_dark) >> 15);
                v = fx_d2[c] >> 8;
                fx_eout += v < 0 ? -v : v;
                v = (int32_t)(((int64_t)v * fx_mk) >> 12);   /* and as loud as it went in (below) */
            } else {
                fx_d1[c] = fx_d2[c] = v << 8;
                fx_eout += v < 0 ? -v : v;
            }
            x[c] = fx_sat16(v);
        }
        for (c = 0; c < 2u; c++) {              /* the second way in: as dark as DARK makes the rest (two plain lowpasses) */
            int32_t v = i < FX_AUXN ? fx_aux[2u * i + c] : 0;
            if (i < FX_AUXN) fx_aux[2u * i + c] = 0;
            fx_ax1[c] += (int32_t)(((int64_t)((v << 8) - fx_ax1[c]) * fx_dark) >> 15);
            fx_ax2[c] += (int32_t)(((int64_t)(fx_ax1[c] - fx_ax2[c]) * fx_dark) >> 15);
            fx_as[c] += ((fx_ax2[c] >> 8) - fx_as[c]) >> 1;
        }
        fx_send[0] += (x[0] - fx_send[0]) >> 1;   /* into the tanks; about 5 kHz: what the half rate cannot carry stays out */
        fx_send[1] += (x[1] - fx_send[1]) >> 1;
        if (!(fx_phase++ & 1u)) {
            fx_hold[0] = fx_send[0]; fx_hold[1] = fx_send[1];
            fx_ah[0] = fx_as[0]; fx_ah[1] = fx_as[1];
            wl = fx_l; wr = fx_r;
        } else {
            int32_t tl = 0, tr = 0, il = (fx_hold[0] + fx_send[0]) >> 1, ir = (fx_hold[1] + fx_send[1]) >> 1;
            int32_t tl2 = fx_sat16(il + ((fx_ah[0] + fx_as[0]) >> 1)), tr2 = fx_sat16(ir + ((fx_ah[1] + fx_as[1]) >> 1));
            uint32_t k;
            /* into the loop at half level, and out of it doubled: a steady tone that sits on one of the loop's own
             * resonances piles up there to 2.6 times what went in (measured), past what its 16-bit lines hold, and was
             * cut off hard inside the loop: a crackle in the tail, the more the longer SPACE and the steadier the drone */
            fx_tick(&fx_tank[0], (tl2 + tr2) >> 2, (tl2 - tr2) >> 2, &tl, &tr);
            fx_tick(&fx_tank[1], (tl2 + tr2) >> 2, (tl2 - tr2) >> 2, &tl, &tr);
            tl *= 2; tr *= 2;
            fx_er[0][fx_erw] = (int16_t)il; fx_er[1][fx_erw] = (int16_t)ir;
            for (k = 0; k < 5u; k++) {
                tl += (fx_er[FX_ER_S[0][k]][(fx_erw - FX_ER_T[0][k]) & (FX_ERN - 1u)] * FX_ER_G[k]) >> 15;
                tr += (fx_er[FX_ER_S[1][k]][(fx_erw - FX_ER_T[1][k]) & (FX_ERN - 1u)] * FX_ER_G[k]) >> 15;
            }
            fx_erw = (fx_erw + 1u) & (FX_ERN - 1u);
            wl = (fx_l + tl) >> 1; wr = (fx_r + tr) >> 1;   /* (between two frames: the line through them) */
            fx_l = tl; fx_r = tr;
        }
        out[2u * i] = fx_q15(x[0], fx_dry) + ((wl * fx_wet) >> 14);
        out[2u * i + 1u] = fx_q15(x[1], fx_dry) + ((wr * fx_wet) >> 14);
    }
}
