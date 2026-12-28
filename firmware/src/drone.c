/* SPDX-License-Identifier: GPL-3.0-only */
/* DRONE: a dark ambient drone synthesizer for the M-VAVE FM-1. This file is the instrument: the nine engines, what they
 * play into (ABYSS, DOOM, CHORALE, the limiters; the space is in drone_fx.h), the screen and the main loop. Below it,
 * platform.c is the platform (updates, the USB rescue, MIDI over USB and the TRS jack, USB audio, keys, knobs, LEDs,
 * the screen, flash storage), and the kit_*.h files the clock, MIDI controllers, the mirror, the backup, VIBE LINK.
 *
 *   keys       with HOLD on a key switches its note on and off; 4 notes at once, over all engines
 *   ARP        HOLD on / off (off lets the drone go); held: every note ends
 *   KNOB 1..4  the engine's four settings (each engine says which, further down)
 *   PRESETS    the engine: A SWARM, B LAYERS, C RESON, D CHOIR, E LYR, F NTRON, G OBJECT, H FLUCTUS, I GRANUM
 *              (what sounds goes on sounding in its own engine)
 *   EDIT       the MORE page: KNOB 1 one more of the engine's, KNOB 2 DRIFT, KNOB 3 ABYSS, KNOB 4 SIZE (the reverb's
 *              room); SELECT is ATTACK and ALGORITHM is RELEASE there
 *   ENV, LFO   an engine's further pages (D, E, F, H, I; E: TUNE, F: SYNC, PWM, SPEED)
 *   SELECT     SPACE: the reverb, off, a tail of 1.5 s .. 60 minutes, or for ever
 *   ALGORITHM  DOOM (E and F: their own DRIVE); with FX held: CHORALE
 *   FX         tapped: FREEZE, the tail as it is now stays
 *   OCT- OCT+  the octave, -3 .. +3 (it wakes at -1)
 *   SAVE       held half a second: everything is saved (nothing is saved by itself). E: tapped, the next tuning
 *   PLAY       starts / stops the transport (our own tempo; with a MIDI clock coming in, the master leads)
 *   GLO        the GLOBAL page: KNOB 1 MIDI channel, KNOB 2 SYNC AUTO / INTERNAL, KNOB 3 tempo, KNOB 4 the click,
 *              REC tapped = tap tempo, SELECT pressed = VIBE LINK OFF > ON > CONTROL; GLO or HOME = back
 *   MASTER     the volume (platform.c); MIDI CC 7 too
 *   MIDI in    notes from USB or the TRS jack, with velocity; pitch bend (+-2), the mod wheel (vibrato), the sustain
 *              pedal, all notes off; a MIDI clock (24 a quarter, START / STOP) runs the transport, locked to it
 *   USB        audio into any DAW or phone (16-bit stereo, 44.1 / 48 kHz), FM-1 Mirror, the backup page
 *
 * Rules of the road (the chip has no FPU and no libgcc): integers only, no float, no 64-bit division.
 * tests/host.c runs this file on a computer: the screen as a PNG, the sound as a WAV.
 * What platform.c and the kit offer: docs/API.md. The chip's rules: docs/RULES.md. */
#include <stdint.h>
static void app_idle(void);
static void clock_rt(uint32_t st);
#define LCD_IDLE app_idle                       /* while the screen's DMA runs: MIDI in (platform.c) */
#define MIDI_RT_HOOK(st) clock_rt(st)           /* clock and transport as they arrive (usb.c, midi_uart.c): kit_clock.h */
#undef APP_NAME
#define APP_NAME "DRONE"                        /* DRONE, its O the circled O: the rescue, the crash and the backup screens say this (their font has no such O) */
#define LCD_MIRROR 1                            /* what is painted also goes to FM-1 Mirror: kit_mirror.h */
#include "platform.c"
#if BOARD_SMK37
#include "smk_wheel.h"
#endif

/* ---- the sound (runs in the audio ISR: keep it short, no flash, no screen) */
#define NV 4u                                   /* notes at once */
#define NOSC 4u
#define NLAY 6u                                 /* MASS: an octave below, an octave above, a twelfth above; two each */                                 /* oscillators a note: the swarm */
static struct {
    volatile uint32_t inc;                      /* phase step per frame: f * 2^32 / 44100 (unbent) */
    volatile int32_t gate;                      /* target level, Q15: 0 = released */
    int32_t amp;                                /* the level now, Q15 << 8: glides to gate, no clicks */
    uint32_t age;
    uint8_t note;
    uint8_t eng;                                /* the engine it was started in: it stays there (PRESETS is for the notes to come) */
    uint32_t ph[NOSC], cur[NOSC];               /* each oscillator: its phase, its step now (it glides to where SPREAD says) */
    int32_t last[NOSC];                         /* what it gave last frame: its neighbour's modulator (WARP) */
    int32_t wp[NOSC], wa[NOSC], tp[NOSC], ta[NOSC];   /* DRIFT: pitch and level wander, Q15, and where they head */
    uint32_t sph;                               /* HORN: the octave below */
    uint32_t lph[NLAY];                         /* MASS: the layers */
    int32_t lfb[NLAY], ll[NLAY];
    uint32_t blfo, mph[3], mi[3];               /* engine B: the sub's breath; METAL: three partials */
    int32_t nlo[2], nbd[2];                     /* AIR: a band of noise, left and right */
    int32_t me, mpan;                           /* METAL: how loud the strike is now, where it sits */
    uint8_t mst;                                /* 0 waiting, 1 swelling, 2 fading */
    int32_t fb[NOSC], sfb;                      /* HORN: each oscillator's own output, smoothed, fed back */
} voice[NV];
static volatile int32_t wheel_q12;              /* the SMK-37's pitch wheel, 1/4096 semitone (MIDI's bend: kit_midi.h) */
static volatile uint32_t click_on;              /* the click on the beat (the GLOBAL page) */
static uint32_t click_left, click_wait, click_inc, click_ph, vib_ph;

/* ---- engine A, the swarm: what its four knobs set (the main loop writes, the ISR reads)
 * SPREAD: 0 unison; 1..8 the four oscillators detuned by so many Hz (not cents: the beat rate stays whatever the
 *   note), by -1, +0.62, -0.38, +1 times the figure; then chords and clusters, in just intonation, 0.15 Hz apart
 * WARP: each oscillator's phase is pushed by its neighbour's last output (a ring of four): phase modulation
 * COLOR: the sine folded: sin(g * pi/2 * sin), mixed in first, then g from 1 to 6
 * DRIFT: each oscillator wanders in pitch (to +-13 cents) and in level, on its own (on the MORE page)
 * HORN: towards low brass. Each oscillator's own output pushes its phase (a sine leans into a saw: all the
 *   harmonics, as a horn's), the more the louder the note is (a horn brightens as it swells); an octave below
 *   joins in; and the sum gets a low horn's body: a peak at 220 Hz, the top rolled off from 900 Hz
 * MASS (MORE page): layers under and over every note, each a pair a few cents apart, one left, one right: first
 *   the octave below (0..6), then the octave above (4..11), then the twelfth above (9..16); WARP (within a pair),
 *   COLOR and HORN shape them as they do the four. The whole is turned
 *   down as they come, so it gets broader, not louder */
#define NSPREAD 19u
#define NAMT 17u                                /* DRIFT, HORN: 0..16 */
static const char *const SPREAD_NAME[NSPREAD] = {"UNISON", "DETUNE 0.03", "DETUNE 0.06", "DETUNE 0.12", "DETUNE 0.25", "DETUNE 0.5", "DETUNE 1", "DETUNE 2", "DETUNE 4", "OCTAVES", "FIFTH", "OPEN 5", "HARM 7", "MINOR", "MINOR 7", "PHRYG", "TRITONE", "CLUSTER", "MICRO"};
static const uint32_t SPREAD_RATIO[NSPREAD][NOSC] = {   /* Q16 */
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 65536, 65536},
    {65536, 65536, 131072, 32768},
    {65536, 98304, 131072, 32768},
    {65536, 98304, 131072, 196608},
    {65536, 98304, 114688, 32768},
    {65536, 78643, 98304, 32768},
    {65536, 78643, 98304, 117965},
    {65536, 69905, 98304, 32768},
    {65536, 69905, 92160, 131072},
    {65536, 69905, 73728, 78643},
    {65536, 67502, 70124, 62915}};
static const uint32_t SPREAD_DET[NSPREAD] = {0, 2922, 5843, 11687, 24348, 48696, 97392, 194783, 389566, 14609, 14609, 14609, 14609, 14609, 14609, 14609, 14609, 14609, 14609};   /* Hz * 2^32 / 44100 */
static const int16_t DET_W[NOSC] = {-256, 158, -98, 256};   /* Q8 */
#define NWARP 65u                               /* WARP: 0..64. 1..12 the gentle end, each a third more than the last; 13..56
                                                 * even steps through the band where the ring turns from tone to noise (measured:
                                                 * 0.08 to 0.29 of a turn); 57..64 on to two full turns. The ISR glides between */
static const uint32_t WARP_K[NWARP] = {         /* 2^17 pushes by a full turn */
    0, 300, 413, 568, 781, 1074, 1477, 2031, 2794, 3843, 5286, 7270, 10000,
    10636, 11273, 11909, 12545, 13182, 13818, 14455, 15091, 15727, 16364, 17000, 17636, 18273,
    18909, 19545, 20182, 20818, 21455, 22091, 22727, 23364, 24000, 24636, 25273, 25909, 26545,
    27182, 27818, 28455, 29091, 29727, 30364, 31000, 31636, 32273, 32909, 33545, 34182, 34818,
    35455, 36091, 36727, 37364, 38000, 48376, 61585, 78400, 99807, 127059, 161752, 205919, 262144};
#define NCOLOR 33u                              /* COLOR: 0..32; under 32768 the folded sine (g = 1) is mixed in by so much, from
                                                 * there on g = value / 32768, up to 6; the ISR glides between them */
static const uint32_t COLOR_G[NCOLOR] = {0, 8192, 16384, 24576, 32768, 34933, 37242, 39703, 42327, 45124, 48106, 51285, 54674, 58287, 62139, 66245, 70623, 75290, 80265, 85569, 91224, 97252, 103679, 110530, 117834, 125621, 133923, 142773, 152208, 162266, 172989, 184421, 196608};
#define NTIME 10u                               /* the attack and the release: so long from or to full level (velocity 127) */
static const uint16_t TIME_MS[NTIME] = {10, 30, 100, 300, 700, 1500, 3000, 6000, 12000, 25000};
static const uint16_t TIME_STEP[NTIME] = {6635, 2212, 664, 221, 95, 44, 22, 11, 6, 3};   /* 11430 * 256 / (ms * 44.1) a frame */
static volatile uint32_t p_spread, p_warp, p_color, p_drift, p_horn;
static volatile uint32_t p_mass;
static uint32_t mass_cur;                       /* MASS as it is now, 0..32768 (glides) */
static uint32_t horn_cur;                       /* HORN as it is now, 0..32768 (glides) */
static int32_t hf_lo[2], hf_bd[2], hl_lo[2], hl_bd[2];   /* the horn's body: two state-variable filters a side, << 6 */
#define HORN_FB 22900                           /* the feedback at full HORN and full level: 1.1 radians */
static uint32_t warp_cur, color_cur;            /* WARP and COLOR as they are now (they glide to the knobs' values: 50 ms) */
static volatile int32_t att_step = 221, rel_step = 44;
static uint32_t rnd_state = 0x2545F491u;
static uint32_t rnd(void) { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return rnd_state; }

/* A sine is looked up, not worked out: the parabola below cost about a hundredth of the FM-1's time for every sine a
 * sample (measured, in the emulator), and an engine has dozens. The table (4096 a turn, and the line between two of them: more exact than the parabola was)
 * is made from it in the first tenth of a second after power-on (d_wake, a few hundred a block); till then the
 * parabola serves */
static int16_t d_sin[4096];
static uint32_t d_warm;                         /* how much of it is made (4096: all; it counts on for CHOIR's curves) */
static int32_t sine_calc(uint32_t ph)           /* a full cycle over 2^32 -> -32767..32767 (a refined parabola, ~0.1 %) */
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y, ay;
    y = (x * (32768 - ax)) >> 13;               /* 4x(1-|x|), Q15 */
    ay = y < 0 ? -y : y;
    y += ((((y * ay) >> 15) - y) * 7373) >> 15; /* + 0.225 (y|y| - y) */
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}
static inline int32_t sine(uint32_t ph)
{
    uint32_t i = ph >> 20;
    int32_t a, b;
    if (d_warm < 4096u) return sine_calc(ph);
    a = d_sin[i]; b = d_sin[(i + 1u) & 4095u];  /* (and the line between two of them: without it a faint hiss stood over a pure tone) */
    return a + (((b - a) * (int32_t)((ph >> 8) & 4095u)) >> 12);
}

/* 24 times a quarter while the transport runs (kit_clock.h, in the ISR): a beat clicks, the bar's first one higher */
static void app_tick(uint32_t tick, uint32_t ofs)
{
    if (tick % 24u || !click_on) return;
    click_wait = ofs;
    click_left = 265;                           /* 6 ms */
    click_ph = 0;
    click_inc = tick % 96u ? 155826907u : 233740360u;   /* 1.6 kHz, 2.4 kHz */
}
#define CLOCK_TICK(tick, ofs) app_tick(tick, ofs)
#include "kit_clock.h"

/* the kit's MIDI in (kit_midi.h) plays the same voices: the pedal and the channel are already applied */
static void play(uint32_t note, uint32_t vel);
static void stop(uint32_t note);
static void all_off(void);
#define MIDI_NOTE(on, note, vel) ((on) ? play(note, vel) : stop(note))
#define MIDI_PANIC() all_off()
#include "kit_midi.h"
#include "drone_fx.h"                           /* DARK and SPACE: every engine plays into them */

/* ---- engine B, the layers: every note is four things, each with its own level
 * SUB: a sine an octave below, in the middle, breathing over 17 s (DRIFT: how deep); SUB on the MORE page: how loud
 * BED: four oscillators in unison (BEAT, which set them 0.03 .. 4 Hz apart, is gone: it was not wanted), two left,
 *   two right; BOW takes them towards a bowed double bass: from sine to saw, the
 *   more the louder the note; the bow's unevenness (the phase shakes a little); and a bass's body: its
 *   resonances at 105 and 215 Hz, little over 1.2 kHz. That is BOW up to 6; from 5 two celli join an octave up,
 *   from 10 two violins two octaves up: a string section
 * AIR: noise through a narrow band two octaves over the note, its own left and right: wind with a pitch
 * METAL: now and then (every 8 s or so, a note) three partials of a struck bar (2.76, 5.4, 8.93 times the note)
 *   swell in over 1.5 s (no attack) and ring out, the high ones first; each strike sits somewhere else */
#define NENG 9u
static const char *const ENG_NAME[NENG] = {"A SWARM", "B LAYERS", "C RESON", "D CHOIR", "E LYR", "F NTRON", "G OBJECT", "H FLUCTUS", "I GRANUM"};   /* (E: drawn with two dots over its Y) */
static volatile uint32_t p_engine, p_bsub = 16, p_bbed, p_bair, p_bmetal, p_btone;
static uint32_t eng_on;                         /* bit e: engine e has a voice sounding (the ISR's) */
static uint8_t v_eng[NV];                       /* the engine each voice was in last block: one that changes hands starts clean */
static volatile uint32_t full_hit;              /* counts the notes that found no voice free */
/* The guard. On the real FM-1 one note of CHOIR takes three quarters of the processor, a note of LAYERS a third: each
 * engine alone was made to fit, together they did not (a CHOIR note and a LAYERS note: a loud rattle, the panel dead).
 * So an engine gives way (a) for what the others are playing: g_oth(e) says how many notes of other engines sound;
 * and (b) by the clock: app_audio measures every block, and where one takes over 80 % of its time g_eco goes up a
 * step (0 .. 4) at once, and comes down again a step after three calm seconds (longer each time it had to go straight
 * back up). CHOIR plays fewer bands, LAYERS drops its doubles, then narrows, then its METAL. Where the last step is
 * not enough, the note that came last is taken out again (the screen says FULL): a note less, never a rattle */
static volatile uint32_t g_eco;
static volatile uint32_t g_kill;                /* the guard's last step: these notes (bit v) are taken out, over a tenth of a second */
static uint32_t g_oth(uint32_t eng);
static int32_t bg[4];
static int32_t bbuf[512], bt_cur, bf_lo[2], bf_bd[2], bl_lo[2], bl_bd[2], b2_lo[2], b2_bd[2];   /* the bed on its own, for BOW's body */
static const uint32_t METAL_R[3] = {180880, 354157, 585433};   /* Q16 */

static uint32_t isqrt32(uint32_t x)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > x) b >>= 2;
    while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

static int32_t cbuf[512], vbuf[512], cst[2][4], vst[2][4];
static int32_t b_nar;                           /* from the fourth note: each note's strings and air on one side only, 0 .. all the way */
static int32_t b_thin = 32768;                  /* the bed's second pair of oscillators: all of them .. none (see engine_b) */   /* BOW's celli and violins, and their bodies */
static uint32_t bvib[NV][4];
static inline int32_t bow_body(int32_t x, int32_t fp, int32_t fl, int32_t *st)   /* a resonance (Q 2) and a top rolled off, summed */
{
    int32_t hi;
    st[0] += (int32_t)(((int64_t)st[1] * fp) >> 15);
    hi = x - st[0] - (st[1] >> 1);
    st[1] += (int32_t)(((int64_t)hi * fp) >> 15);
    st[2] += (int32_t)(((int64_t)st[3] * fl) >> 15);
    hi = x - st[2] - (int32_t)(((int64_t)st[3] * 40960) >> 15);
    st[3] += (int32_t)(((int64_t)hi * fl) >> 15);
    return st[2] + st[1];
}

static void engine_b(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k;
    int32_t hk, ba, sg[2];                      /* BOW: the bass (all of it by 6), the celli (from 5 to 11), the violins (from 10) */
    const uint32_t bt = 0;                      /* (BEAT was here: SPREAD's first nine places. Now always the first: unison) */
    bg[0] += ((int32_t)(p_bsub * 2048u) - bg[0]) / 4;   /* SUB: none .. all of it (all: as it always was) */
    if (n > 256u) n = 256u;
    for (i = 0; i < 2u * n; i++) bbuf[i] = 0;
    bt_cur += ((int32_t)(p_btone * 1024u) - bt_cur) / 4;   /* (BOW: 0..32) */
    ba = bt_cur > 12288 ? 32768 : (bt_cur * 8) / 3;
    hk = (ba * 31200) >> 15;                    /* 1.5 radians at full level: nearly a saw, as a bowed string */
    sg[0] = (bt_cur < 10240 ? 0 : bt_cur > 22528 ? 12288 : bt_cur - 10240) * 19661 / 12288;   /* the celli: to 0.6 */
    sg[1] = (bt_cur < 20480 ? 0 : bt_cur - 20480) * 13107 / 12288;                            /* the violins: to 0.4 */
    sg[0] = (sg[0] * bg[1]) >> 15; sg[1] = (sg[1] * bg[1]) >> 15;                             /* (BED: how loud all the strings are) */
    for (i = 0; i < 2u * n; i++) cbuf[i] = vbuf[i] = 0;
    /* Three notes of it came late on the real FM-1 (two did not). A note cost twelve sines a sample; now: the violins
     * and the celli are not worked out where BOW has them silent (BOW 12, as it wakes: no violins), nor their bodies;
     * and from the third note on the bed's second pair of oscillators goes (with BEAT gone they are in unison with the
     * first pair, only DRIFT sets them apart): it fades out over half a second and comes back when a note is let go */
    { uint32_t nb = g_oth(1u), eco = g_eco; for (v = 0; v < NV; v++) if (voice[v].eng == 1u && (voice[v].amp || voice[v].gate)) nb++;   /* (the other engines' notes count as its own; one of CHOIR for two) */
      b_thin += ((nb >= 3u || eco >= 1u ? 0 : 32768) - b_thin) / 12; if ((nb >= 3u || eco >= 1u) && b_thin < 64) b_thin = 0;
      if (eco >= 3u) bg[3] -= bg[3] / 4 + (bg[3] > 0);   /* (the guard's third step: no METAL) */
      /* and from the fourth note each note keeps its celli, violins and air on one side only (the notes by turns left
       * and right, a little louder there: the chord stays as wide and as loud), half the work for them */
      b_nar += ((nb >= 4u || eco >= 2u ? 32768 : 0) - b_nar) / 12; if ((nb >= 4u || eco >= 2u) && b_nar > 32704) b_nar = 32768; if (nb < 4u && eco < 2u && b_nar < 64) b_nar = 0; }
    bg[1] += ((int32_t)(p_bbed * 2048u) - bg[1]) / 4;
    bg[2] += ((int32_t)(p_bair * 1024u) - bg[2]) / 4;   /* (AIR: 0..32) */
    bg[3] += ((int32_t)(p_bmetal * 2048u) - bg[3]) / 4;
    for (i = 0; i < 4u; i++) if (bg[i] > 0 && bg[i] < 4) bg[i] = 0;   /* (the division leaves 1 .. 3 on the way to nothing: a layer at
                                                 * that level was still worked out, at full cost) */
    for (v = 0; v < NV; v++) {
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16);
        uint32_t ph[NOSC], st[NOSC], sph = voice[v].sph, sst = base >> 1, mph[3], mst[3], fq;
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, fb[NOSC], oa[NOSC], ma[3], sl, ag, me, pl, pr;
        int32_t nlo[2], nbd[2], lfb[4];
        uint32_t lph[4], lst[4], nbo = b_thin ? NOSC : 2u;
        const int32_t thq = (int32_t)(1073741824u / (uint32_t)(32768 + b_thin));   /* 1 / (1 + pair), Q15 */
        const uint32_t keep = v & 1u;           /* the side this note keeps when four sound */
        const int32_t gkp = 32768 + ((13573 * b_nar) >> 15), gdr = 32768 - b_nar;   /* the side kept: to 1.41; the other: to nothing */
        int32_t sgk[4], agk[2];
        if (voice[v].eng != 1u) continue;
        if (!amp && !g) { voice[v].me = 0; voice[v].mst = 0; continue; }
        for (k = 0; k < NOSC; k++) {            /* BED: as the swarm's oscillators wander */
            uint32_t t = base;
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            if (!(rnd() & 127u)) voice[v].ta[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
            voice[v].wa[k] += (voice[v].ta[k] - voice[v].wa[k]) >> 7;
            t += (uint32_t)(((int32_t)SPREAD_DET[bt] * DET_W[k]) >> 8);
            t += (uint32_t)(int32_t)(((int64_t)t * (voice[v].wp[k] * drift)) >> 26);
            voice[v].cur[k] = amp ? voice[v].cur[k] + (uint32_t)((int32_t)(t - voice[v].cur[k]) >> 3) : t;
            st[k] = voice[v].cur[k]; ph[k] = voice[v].ph[k]; fb[k] = voice[v].fb[k];
            oa[k] = ((32767 - (((voice[v].wa[k] + 32768) * drift * 716) >> 15)) * bg[1]) >> 15;
        }
        if (sg[0] | sg[1]) {                    /* the other strings: two celli an octave up, two violins two octaves up, each
                                                 * a few cents off and with its own slow, slight vibrato (4 cents) */
            static const uint32_t VIB[4] = {2670000u, 3010000u, 3350000u, 3640000u};   /* 4.7, 5.3, 5.9, 6.4 Hz a block */
            for (k = 0; k < 4u; k++) {
                uint32_t t = base << (1u + (k >> 1)), d = (t >> 10) * (k & 1u ? 3u : 5u);
                t = k & 1u ? t + d : t - d;
                bvib[v][k] += VIB[k];
                t += (uint32_t)(int32_t)(((int64_t)t * ((sine(bvib[v][k]) * 75) >> 15)) >> 15);
                lst[k] = base > (0x30000000u >> (k >> 1)) || !sg[k >> 1] ? 0u : t;   /* (too high, or not playing: left out) */
                lph[k] = voice[v].lph[k]; lfb[k] = voice[v].lfb[k];
            }
        }
        voice[v].blfo += 1466616u;              /* SUB: 17 s a breath */
        sl = ((32767 - ((((sine(voice[v].blfo) + 32767) >> 1) * drift * 819) >> 15)) * bg[0]) >> 15;   /* DRIFT 16: down to 0.6 */
        fq = ((base >> 14) * 804u) >> 8;        /* AIR: the band's place, 2 pi f / fs in Q15, two octaves up; under 6 kHz */
        fq += (uint32_t)(((int32_t)fq * (voice[v].wa[1] >> 3)) >> 15);   /* (it wanders an eighth either way) */
        if (fq > 24000u) fq = 24000u;
        if (fq < 16u) fq = 16u;
        ag = (int32_t)(1880000u / isqrt32(fq));  /* (as loud wherever the band is) */
        ag = (ag * bg[2]) >> 15;
        nlo[0] = voice[v].nlo[0]; nlo[1] = voice[v].nlo[1]; nbd[0] = voice[v].nbd[0]; nbd[1] = voice[v].nbd[1];
        me = voice[v].me;                       /* METAL */
        if (!voice[v].mst) {
            if (bg[3] && g && !(rnd() & 255u)) {   /* (1.5 s or so after the last one is gone) */
                int32_t det = (int32_t)(rnd() >> 24) - 128;   /* each strike up to 0.8 % off */
                voice[v].mst = 1;
                voice[v].mpan = 6553 + (int32_t)(rnd() % 19661u);   /* a fifth to four fifths of the way across */
                for (k = 0; k < 3u; k++) {
                    uint64_t t = ((uint64_t)base * METAL_R[k]) >> 16;
                    t += (uint64_t)((int64_t)t * det >> 14);
                    voice[v].mi[k] = t > 0x70000000u ? 0u : (uint32_t)t;   /* (over 19 kHz: left out) */
                }
            }
        }
        if (voice[v].mst == 1u) { me += 126; if (me >= 32767) { me = 32767; voice[v].mst = 2; } }
        else { me -= (me >> 8) + 1; if (me < 1000) voice[v].mst = 0; }   /* (the next may swell from here) */
        if (!voice[v].mst && me) me -= (me >> 8) + 1;
        voice[v].me = me;
        ma[0] = (me * bg[3]) >> 16;
        ma[1] = (((me * me) >> 15) * bg[3]) >> 17;
        ma[2] = (((((me * me) >> 15) * me) >> 15) * bg[3]) >> 18;
        for (k = 0; k < 3u; k++) { mph[k] = voice[v].mph[k]; mst[k] = voice[v].mi[k]; if (!mst[k]) ma[k] = 0; }
        pr = voice[v].mpan; pl = 32767 - pr;
        for (k = 0; k < 4u; k++) {
            sgk[k] = (sg[k >> 1] * ((k & 1u) == keep ? gkp : gdr)) >> 15;
            if (!sgk[k] && (sg[0] | sg[1])) lst[k] = 0;
        }
        for (k = 0; k < 2u; k++) agk[k] = ((ag >> 2) * (k == keep ? gkp : gdr)) >> 15;
        for (i = 0; i < n; i++) {
            int32_t o[NOSC], l, r, s, hv, av;
            uint32_t jt;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            hv = (hk * (5000 + (amp >> 8))) >> 14;
            jt = ba ? (uint32_t)((((int32_t)rnd() >> 16) * ba) >> 5) : 0u;   /* the bow never runs evenly: the phase shakes (to 0.8 % of a turn) */
            for (k = 0; k < nbo; k++) {
                ph[k] += st[k];
                s = sine(ph[k] + (k & 1u ? jt : 0u - jt) + (uint32_t)(fb[k] * hv));
                fb[k] = (fb[k] + s) >> 1;
                o[k] = (s * oa[k]) >> 15;
            }
            if (nbo > 2u) { o[0] = ((o[0] + ((o[3] * (b_thin >> 1)) >> 14)) * thq) >> 15; o[1] = ((o[1] + ((o[2] * (b_thin >> 1)) >> 14)) * thq) >> 15; }   /* (as loud with the pair, without it, and between) */
            av = ((amp >> 8) * vol) >> 15;      /* the note's level and the volume, once for all its layers */
            bbuf[2u * i] += (o[0] * av) >> 15;   /* (the bed: to its body, below) */
            bbuf[2u * i + 1u] += (o[1] * av) >> 15;
            l = r = 0;
            if (sg[0] | sg[1]) {
                int32_t hs = (31200 * (5000 + (amp >> 8))) >> 14;
                for (k = 0; k < 4u; k++) {
                    if (!lst[k]) continue;
                    lph[k] += lst[k];
                    s = sine(lph[k] + (k & 1u ? jt : 0u - jt) + (uint32_t)(lfb[k] * hs));
                    lfb[k] = (lfb[k] + s) >> 1;
                    s = (((s * sgk[k]) >> 15) * av) >> 15;
                    if (k < 2u) cbuf[2u * i + k] += s; else vbuf[2u * i + k - 2u] += s;
                }
            }
            sph += sst;
            s = (sine(sph) * sl) >> 16;
            l += s; r += s;
            for (k = 0; k < 2u; k++) if (agk[k]) {
                int32_t hi;
                nlo[k] += ((nbd[k] >> 3) * (int32_t)fq) >> 12;   /* (in 32 bits: the band is noise, three bits less of it are not missed) */
                hi = ((int32_t)(rnd() >> 17) - 16384) - nlo[k] - (nbd[k] >> 3);
                nbd[k] += ((hi >> 3) * (int32_t)fq) >> 12;
                if (k) r += ((nbd[1] >> 4) * agk[1]) >> 9; else l += ((nbd[0] >> 4) * agk[0]) >> 9;
            }
            if (me) {
                s = 0;
                for (k = 0; k < 3u; k++) { mph[k] += mst[k]; s += (sine(mph[k]) * ma[k]) >> 15; }
                l += (s * pl) >> 15; r += (s * pr) >> 15;
            }
            out[2u * i] += (l * av) >> 15;
            out[2u * i + 1u] += (r * av) >> 15;
        }
        for (k = 0; k < NOSC; k++) { voice[v].ph[k] = ph[k]; voice[v].fb[k] = fb[k]; }
        for (k = 0; k < 3u; k++) voice[v].mph[k] = mph[k];
        voice[v].sph = sph; voice[v].amp = amp;
        if (sg[0] | sg[1]) for (k = 0; k < 4u; k++) { voice[v].lph[k] = lph[k]; voice[v].lfb[k] = lfb[k]; }
        voice[v].nlo[0] = nlo[0]; voice[v].nlo[1] = nlo[1]; voice[v].nbd[0] = nbd[0]; voice[v].nbd[1] = nbd[1];
    }
    for (i = 0; i < 2u * n; i++) {              /* BOW's body: a double bass's: its two low resonances (105 and 215 Hz),
                                                 * and little over 1.2 kHz */
        uint32_t c = i & 1u;
        int32_t x = bbuf[i] << 6, hi;
        if (ba) {
            bf_lo[c] += (int32_t)(((int64_t)bf_bd[c] * 490) >> 15);
            hi = x - bf_lo[c] - (int32_t)(((int64_t)bf_bd[c] * 10923) >> 15);   /* Q 3 */
            bf_bd[c] += (int32_t)(((int64_t)hi * 490) >> 15);
            b2_lo[c] += (int32_t)(((int64_t)b2_bd[c] * 1004) >> 15);
            hi = x - b2_lo[c] - (b2_bd[c] >> 1);                                 /* Q 2 */
            b2_bd[c] += (int32_t)(((int64_t)hi * 1004) >> 15);
            bl_lo[c] += (int32_t)(((int64_t)bl_bd[c] * 5595) >> 15);
            hi = x - bl_lo[c] - (int32_t)(((int64_t)bl_bd[c] * 40960) >> 15);
            bl_bd[c] += (int32_t)(((int64_t)hi * 5595) >> 15);
            x += (int32_t)(((int64_t)(bl_lo[c] - x) * ba) >> 15);
            x += (int32_t)(((int64_t)(bf_bd[c] + (b2_bd[c] >> 1)) * ba) >> 15);
            x -= (int32_t)(((int64_t)x * ba * 3) >> 18);                /* (as loud as without) */
        } else bf_lo[c] = bf_bd[c] = bl_lo[c] = bl_bd[c] = b2_lo[c] = b2_bd[c] = 0;
        if (sg[0] || cst[c][0] || cst[c][1] || cst[c][2] || cst[c][3]) x += bow_body(cbuf[i] << 6, 1027, 9306, cst[c]);    /* the celli's body: 220 Hz, little over 2 kHz (only while they play or it still rings) */
        if (sg[1] || vst[c][0] || vst[c][1] || vst[c][2] || vst[c][3]) x += bow_body(vbuf[i] << 6, 2240, 16175, vst[c]);   /* the violins': 480 Hz, little over 3.5 kHz */
        x -= (int32_t)(((int64_t)x * (sg[0] + sg[1])) >> 16);   /* (the more play, the less each) */
        out[i] += (x + 32) >> 6;
    }
}

/* ---- engine C, resonating metal: every note is eight modes of a thing that rings (a string, a tube, a bar, a
 * plate, a bell, a gong: MODEL says which, by where the modes lie), set ringing by noise (a bow, wind) or by strikes.
 * A narrow resonance fed with noise is a sine whose level wanders, the slower the narrower: so each mode is a sine
 * (in tune by construction, any length of ring, nothing that can blow up) times a level that follows noise or strikes
 * through a lowpass. RING: how slowly (20 Hz .. 0.02 Hz: a thud .. minutes); the high modes ring shorter.
 * DUST: from steady noise to strikes (one a second or so a note, all its modes at once). BRIGHT: how much of the
 * high modes. SUB (MORE): a sine an octave below, for what metal has not got */
#define NMODE 8u
#define NMODEL 8u                               /* the last one is no body but a scale: Hijaz (1, b2, 3, 4, 5, b6, b7, 8; just) */
static const char *const MODEL_NAME[NMODEL] = {"HARMONIC", "STRING", "TUBE", "BAR", "PLATE", "BELL", "GONG", "HIJAZ"};
static const uint32_t MODEL_R[NMODEL][NMODE] = {   /* Q16 */
    {65536, 131072, 196608, 262144, 327680, 393216, 458752, 524288},
    {65536, 131853, 199717, 269863, 342988, 419737, 500699, 586405},
    {65536, 196608, 327680, 458752, 589824, 720896, 851968, 983040},
    {65536, 180617, 354157, 585433, 874578, 1221460, 1626276, 2088632},
    {65536, 104464, 139985, 150471, 173867, 191234, 206832, 229442},
    {32768, 65536, 77529, 98697, 131072, 164758, 174457, 197329},
    {65536, 86508, 112067, 136970, 169083, 205128, 245105, 289014},
    {65536, 69905, 81920, 87381, 98304, 104858, 116508, 131072}};
#define HJ_PM 41730                             /* the push at BRIGHT 16, of 2^14 a unit of sine: 2.6 radians */
#define HJ_STRIKE 256u                          /* a strike's level, Q8 */
#define HJ_CHOKE 40u                            /* blocks: 0.23 s */
#define HJ_CHOKE_RI 6u
/* PLATE, BELL and GONG keep all eight modes close over the note (to 3.5, 3 and 4.4 times it; a BAR's go to 32), so a
 * low note of theirs lies where the ear hears little: as much signal, 5 to 10 dB less loud. Made up (not all of it:
 * the way out has only so much room): 4, 7 and 5 dB at C3 and under, less the higher, nothing from F#5 */
static const uint16_t MODEL_MK[NMODEL] = {0, 0, 0, 0, 150, 317, 199, 0};   /* Q8, over 1 */
#define NRING 33u
static const uint16_t RING_A[NRING] = {32768, 26720, 21788, 17767, 14488, 11814, 9633, 7855, 6405, 5223, 4259, 3473, 2832, 2309, 1883, 1535, 1252, 1021, 833, 679, 554, 451, 368, 300, 245, 200, 163, 133, 108, 88, 72, 59, 48};   /* Q16, a block */
static const uint16_t RING_G[NRING] = {443, 506, 573, 646, 726, 813, 909, 1014, 1129, 1257, 1397, 1552, 1723, 1912, 2120, 2351, 2607, 2889, 3202, 3548, 3931, 4355, 4824, 5344, 5919, 6556, 7261, 8042, 8906, 9863, 10923, 12097, 13397};   /* Q8 */
static volatile uint32_t p_cmodel, p_cring, p_cdust, p_cbright, p_csub;
static struct { uint32_t ph[NMODE], cur[NMODE]; int32_t e[NMODE], nz[NMODE], sk[NMODE]; uint8_t ck[NMODE]; } cv[NV];   /* (nz: the wind, smoothed once before it moves the level) */
static int32_t cg[3];                           /* DUST, BRIGHT, SUB as they are now (they glide) */
static uint32_t c_model;                        /* the MODEL that sounds (the knob's, once the fade is through) */
static int32_t c_fade = 32768;                  /* the modes' level while MODEL changes, Q15 */
static uint32_t ab_low;                         /* the lowest mode sounding (a phase step; 0: none): ABYSS's grit keeps above it (see there) */

static void engine_c(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k, model, ring = p_cring > 32u ? 32u : p_cring, scale_m, snap = 0;
    int32_t slope, f0 = c_fade, fs, hjk;
    /* MODEL turned: the modes do not slide to where the new body has them (a swoop, and a jump in level): they are
     * faded out (60 ms), put where they belong, and come back (120 ms). SUB sounds through it */
    if (p_cmodel % NMODEL != c_model) {         /* (put there in a block that begins silent: not in the last of the fade) */
        if (!c_fade) { c_model = p_cmodel % NMODEL; snap = 1; } else { c_fade -= 3277; if (c_fade < 0) c_fade = 0; }
    }
    else if (c_fade < 32768) { c_fade += 1638; if (c_fade > 32768) c_fade = 32768; }
    fs = (c_fade - f0) / (int32_t)n;
    model = c_model; scale_m = model == NMODEL - 1u;
    /* Hijaz is a scale, not a body: its eight are degrees within an octave, pure sines, so there is nothing over
     * 300 Hz of a low note and BRIGHT had nothing to bring out. BRIGHT gives each degree its overtones instead (it
     * modulates its own phase, to 2.6 radians: from a sine to something plucked); at 0 it is as pure as it was */
    hjk = scale_m ? ((cg[1] - 11469) * HJ_PM) >> 14 : 0;
    cg[0] += ((int32_t)(p_cdust * 2048u) - cg[0]) / 4;
    cg[1] += ((int32_t)(11469u + p_cbright * 1331u) - cg[1]) / 4;   /* each mode so much of the one below: 0.35 .. 1 */
    cg[2] += ((int32_t)(p_csub * 2048u) - cg[2]) / 4;
    slope = scale_m ? 27853 + (cg[1] - 11469) * 3 / 13 : cg[1];   /* (a scale: its degrees nearly alike, 0.85 .. 1) */
    for (v = 0; v < NV; v++) {
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16), sph = voice[v].sph, sst = base >> 1;
        uint32_t ph[NMODE], st[NMODE], strike, pick;
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, e[NMODE], es[NMODE], lv[NMODE], w = 32767, mk = 256;
        if (voice[v].eng != 2u) continue;
        if (!amp && !g) { for (k = 0; k < NMODE; k++) { cv[v].e[k] = 0; cv[v].nz[k] = 0; cv[v].sk[k] = 0; cv[v].ck[k] = 0; } continue; }
        { uint32_t lo = (uint32_t)(((uint64_t)base * MODEL_R[model][0]) >> 16); if (!ab_low || lo < ab_low) ab_low = lo; }
        for (k = 0; k < NOSC; k++) {            /* DRIFT: as the swarm's oscillators wander */
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
        }
        if (MODEL_MK[model] && base) {          /* where the note is: log2 of its step, Q8 (C3: 6042), 2.5 octaves from there */
            uint32_t b = base, ex = 31u;
            int32_t t;
            while (!(b & 0x80000000u)) { b <<= 1; ex--; }
            t = 640 - ((int32_t)(ex * 256u + ((b >> 23) & 255u)) - 6042);
            t = t < 0 ? 0 : t > 640 ? 640 : t;
            mk += (int32_t)MODEL_MK[model] * t / 640;
        }
        strike = g && !(rnd() & 127u);          /* one every 0.7 s or so */
        pick = rnd() & 7u;                      /* (a scale: a strike plays one of its degrees) */
        for (k = 0; k < NMODE; k++) {
            uint64_t t = ((uint64_t)base * MODEL_R[model][k]) >> 16;
            uint32_t ri = scale_m ? ring : ring > 2u * k ? ring - 2u * k : 0u;
            int32_t in, gq = RING_G[ri], wd = voice[v].wp[k & 3u] * drift;
            int64_t de;
            if (scale_m && strike && k < 6u) {  /* Hijaz: its degrees a semitone apart (1 b2, 3 4, 5 b6) are one string each: */
                if (pick == (k ^ 1u)) cv[v].ck[k] = HJ_CHOKE;   /* a strike on one stops the other (two sines a semitone apart beat, */
                else if (pick == k) cv[v].ck[k] = 0;            /* 50 to 75 times a second up here: a buzz) */
            }
            if (cv[v].ck[k]) { cv[v].ck[k]--; if (ri > HJ_CHOKE_RI) { ri = HJ_CHOKE_RI; gq = RING_G[ri]; } }   /* (damped in 40 ms or so: no click) */
            t += (uint64_t)(((int64_t)t * (k & 4u ? -wd : wd)) >> 26);
            lv[k] = t > 0x70000000u ? 0 : w;    /* (over 19 kHz: left out) */
            w = (w * slope) >> 15;
            cv[v].cur[k] = amp && !snap ? cv[v].cur[k] + (uint32_t)((int32_t)((uint32_t)t - cv[v].cur[k]) >> 3) : (uint32_t)t;
            st[k] = cv[v].cur[k]; ph[k] = cv[v].ph[k]; e[k] = cv[v].e[k];
            in = (int32_t)(((int64_t)(((int32_t)(rnd() >> 16) - 32768) * gq >> 8) * (32768 - cg[0])) >> 15);   /* the noise: as loud whatever RING */
            /* The wind moved the level through one smoothing only: that leaves noise far out on both sides of every
             * mode (6 dB an octave), and under the lowest one it lies bare: a rumble about 40 Hz under a 69 Hz hum
             * (measured: -23 dB of the whole from 28 to 56 Hz). Smoothed twice it falls away twice as fast; 1.41
             * times as much goes in, so the mode is as loud */
            cv[v].nz[k] += (int32_t)(((int64_t)(((in * 181) >> 7) - cv[v].nz[k]) * RING_A[ri]) >> 16);
            in = cv[v].nz[k];
            if (scale_m && cv[v].ck[k]) in = cv[v].nz[k] = cv[v].sk[k] = 0;   /* (Hijaz: a string that is stopped is not fed: it was kept fluttering by the wind) */
            if (strike && scale_m) { if (k == pick) cv[v].sk[k] += (int32_t)(((int64_t)((e[k] < 0 || (!e[k] && (rnd() & 1u)) ? -32767 : 32767) * ((gq * 13 * HJ_STRIKE) >> 16)) * cg[0]) >> 15); }   /* (as hard whatever RING: the leveller before the space sees to the sum; the way it swings already, so a strike adds and never turns it over) */
            else if (strike) {                  /* the strike: 6.5 times that, once; the way the mode swings already (it adds, it never turns it over) */
                int32_t sv = (int32_t)(rnd() >> 16) - 32768;
                if ((sv < 0) != (e[k] < 0) && e[k]) sv = -sv;
                cv[v].sk[k] += (int32_t)(((int64_t)(sv * ((gq * 13) >> 9)) * cg[0]) >> 15);
            }
            {                                   /* a strike moves a mode's level over three periods of that mode, not within one block: a
                                                 * low mode stepped in 6 ms (less than half its swing) is no strike but a thump, spread about 40 Hz */
                int32_t as = (int32_t)(cv[v].cur[k] / 1536u), dsk;
                as = as > 32768 ? 32768 : as < 1000 ? 1000 : as;
                dsk = (int32_t)(((int64_t)cv[v].sk[k] * as) >> 15);
                cv[v].sk[k] -= dsk;
                in += dsk;
            }
            de = ((int64_t)(in - (e[k] >> 8)) * RING_A[ri]) >> 8;
            de += e[k];
            if (de > 16776960) de = 16776960;
            if (de < -16776960) de = -16776960;
            es[k] = ((int32_t)de - e[k]) / (int32_t)n;
            cv[v].e[k] = e[k] + es[k] * (int32_t)n;
        }
        for (i = 0; i < n; i++) {
            int32_t l = 0, r = 0, s;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            for (k = 0; k < NMODE; k++) {
                ph[k] += st[k];
                e[k] += es[k];
                s = sine(ph[k]);
                if (hjk) s = sine(ph[k] + (uint32_t)(s * hjk));   /* (Hijaz, BRIGHT: each degree pushed by itself: its overtones come) */
                s = (((s * (e[k] >> 8)) >> 15) * lv[k]) >> 15;
                if (k & 1u) r += s; else l += s;
            }
            s = l; l = (3 * l + r) >> 2; r = (3 * r + s) >> 2;   /* the modes by turns left and right, a quarter into the other */
            { int32_t fg = (mk * ((f0 + fs * (int32_t)i) >> 7)) >> 8; l = (l * fg) >> 8; r = (r * fg) >> 8; }   /* (the make-up, and MODEL's fade) */
            sph += sst;
            s = (sine(sph) * cg[2]) >> 16;
            l += s; r += s;
            out[2u * i] += (((l * (amp >> 8)) >> 15) * vol) >> 15;
            out[2u * i + 1u] += (((r * (amp >> 8)) >> 15) * vol) >> 15;
        }
        for (k = 0; k < NMODE; k++) cv[v].ph[k] = ph[k];
        voice[v].sph = sph; voice[v].amp = amp;
    }
}

/* ---- engine D, the choir. A choir is not one voice many times: on every harmonic of the note stand as many tones as
 * there are singers, each a little off and wavering, and together they are a narrow band of noise about that
 * harmonic, the wider the higher (PADsynth's plan, Nasca Octavian Paul's; there a table made ahead, here made as it
 * sounds: two slow noises a quarter turn apart times a cosine and a sine at the harmonic, which is that band). How
 * loud each band is says the vowel: the throat's resonances (four formants where a bass has them, and the chest
 * under them) stay where they are whatever is sung.
 * Every note: the section at the note (its harmonics to 44) and basses an octave below (what they add between).
 * VOWEL: U, O, A, E, I and all between. CHOIR: how many sing, by how wide the bands are (6 .. 23 cents either way:
 *   a few voices in tune .. a hall full). SWELL: each section fades and comes back in its own time.
 * MOVE: the throats wander between the vowels, two of them, each on its own. THROAT (MORE): giants .. children.
 * On the VOICES page (ENV):
 * HARMONY: three more sections a note, one after the other, each on a degree of the Hijaz scale over the note
 *   (first the fifth, the third, the octave); every six seconds or so one glides to another degree
 * GHOST: one more an octave up, falsetto: a small throat, soft, never loud */
#define DNC 76u                                 /* bands a note: 32 at it, 8 below, 3 x 10 HARMONY, 6 GHOST */
#define DEN 128u                                /* the throat's curve: every 48 Hz to 6 kHz */
#define D_GAIN 250                              /* Q8: as loud as the other engines */
static const uint16_t VOWEL_F[5][4] = {{350, 600, 2400, 2675}, {400, 750, 2400, 2600}, {600, 1040, 2250, 2450},
                                       {400, 1620, 2400, 2800}, {250, 1750, 2600, 3050}};   /* U O A E I (a bass's) */
static const uint16_t VOWEL_A[5][4] = {{32767, 3277, 823, 1305}, {32767, 9235, 2920, 3277}, {32767, 14637, 11627, 11627},
                                       {32767, 8231, 11627, 8231}, {32767, 1036, 5193, 2603}};   /* 0, -20, -32, -28 dB .. */
static const uint16_t D_HB[4] = {110, 120, 150, 160};   /* (wide: narrow, the one harmonic under a formant rang on by itself, 15 dB over its neighbours: a tone held over the note) */   /* half of how wide each formant is, Hz */
static const uint16_t D_SIZE[6] = {1024, 1075, 963, 922, 1050, 1290};   /* each section's throats, Q10 (the basses': larger; the ghosts': small) */
static const uint8_t D_TAB[6] = {0, 1, 1, 0, 1, 1}, D_OFS[7] = {0, 32, 40, 50, 60, 70, 76};
static const char *const VOWEL_NAME[5] = {"U", "O", "A", "E", "I"};
static volatile uint32_t p_dvowel, p_dchoir, p_dswell, p_dmove, p_dthroat, p_dharm, p_dghost;
static uint16_t denv[2][DEN];                   /* the two throats' curves as they are now */
static uint32_t denv_i, dready;
static int32_t dg[4], dmv[2], dmt[2], dpp[2];
static struct {
    uint32_t ph[DNC], st[DNC];                  /* each band: its phase, its step (0: silent) */
    int32_t si[DNC], sq[DNC];                   /* its two noises */
    int32_t ci[DNC], cq[DNC], di[DNC], dq[DNC]; /* what they give now (Q15 << 8) and a sample's step */
    int32_t dz[6], dzt[6];                      /* SWELL: how far each section has faded */
} dv[NV];
static int32_t d_a[DNC];
static int32_t d_nrm = 32768;                   /* a chord is no louder than a note (see engine_d) */
static uint8_t d_act[DNC], d_bus[DNC];          /* (d_bus: where each band sits: 0 the middle, 1 left, 2 right) */
/* The FM-1 has the time for about thirty bands at once: one note. Two notes (fifty) came late, block after block: a
 * rattle (heard on the first real FM-1). So all the notes that sound share what one note may have, each by how loud
 * it is just now: a note that fades gives up its upper bands one by one as it goes, the one that comes takes them
 * as it rises, and a chord held is duller than a note, never broken. D_PRI: which bands a note keeps first (its
 * first twelve harmonics, the basses' first four, the next eight, a few of each HARMONY and the GHOST, the rest) */
#ifdef DRONE_PLUGIN
#define D_BUDGET (DNC * NV)                     /* (a computer has the time: every note all its bands) */
#else
#define D_BUDGET 32u
#endif
#define D_MIN 6u
static const uint8_t D_PRI[DNC] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 32, 33, 34, 35, 12, 13, 14, 15, 16, 17, 18, 19, 40, 41, 42, 43, 50, 51, 52, 53, 60, 61, 62, 63, 70, 71, 72, 36, 37, 38, 39, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 44, 45, 46, 47, 48, 49, 54, 55, 56, 57, 58, 59, 64, 65, 66, 67, 68, 69, 73, 74, 75};
static uint8_t d_allow[DNC];
static uint32_t dhc[NV][3];                     /* HARMONY: where each is over the note (Q16), and where he goes */
static uint8_t dht[NV][3] = {{4, 2, 7}, {4, 2, 7}, {4, 2, 7}, {4, 2, 7}};
static uint32_t g_isqrt(uint32_t x);

static void d_curve(uint32_t cnt)               /* the next cnt points of the throats' curves */
{
    for (; cnt; cnt--, denv_i = (denv_i + 1u) % (2u * DEN)) {
        uint32_t t = denv_i / DEN, j = denv_i % DEN, ix = (uint32_t)dpp[t] >> 8, k, sum;
        int32_t fr = dpp[t] & 255, f = (int32_t)j * 48, c;
        c = (int32_t)(2949120000u / (uint32_t)(f * f + 90000));   /* the chest: all of it under 300 Hz, steeply less over it */
        c = (c * c) >> 15;
        sum = (uint32_t)((((c * c) >> 15) * 13107) >> 15);   /* (in power the fourth: it must not lie under everything as a floor) */
        for (k = 0; k < 4u; k++) {
            int32_t ff = VOWEL_F[ix][k] + (((int32_t)VOWEL_F[ix + 1u][k] - (int32_t)VOWEL_F[ix][k]) * fr >> 8);
            int32_t a = VOWEL_A[ix][k] + (((int32_t)VOWEL_A[ix + 1u][k] - (int32_t)VOWEL_A[ix][k]) * fr >> 8);
            int32_t d = f - ff, hb = D_HB[k] * D_HB[k];
            if (k >= 2u) a = (a * 13) >> 5;       /* (8 dB softer: where the old choir had them) */
            { uint32_t q = (uint32_t)(hb << 15) / (uint32_t)(d * d + hb);   /* a resonance falls 12 dB an octave on either side, not 6: with 6 the
                                                                             * harmonics from 1 to 1.5 kHz of an U stood 25 dB over where they belong (a tone held high) */
              sum += (uint32_t)(((a * a) >> 15) * (int32_t)((q * q) >> 15)) >> 15; }
        }
        if (sum > 65535u) sum = 65535u;
        denv[t][j] = (uint16_t)g_isqrt(sum << 14);
    }
}

#ifdef D_DBG
#include <stdio.h>
static uint32_t d_dbg_blk, d_dbg_sum, d_dbg_max;
#endif
static void d_wake(void)                        /* every block from power-on, till the tables are made: the sine a few hundred a block, then the
                                                 * curves (all at once in the block of the first note, that block came late) */
{
    uint32_t k;
    if (d_warm >= 4096u + 2u * DEN) return;
    if (!d_warm) for (k = 0; k < DNC; k++) d_bus[k] = (uint8_t)(k < 3u || k % 5u == 0u ? 0u : ((k ^ (k >> 1)) & 1u) ? 1u : 2u);   /* the note's first three (most of it) and every fifth in the middle, the others in pairs left and right */
    if (d_warm < 4096u) { for (k = 0; k < 256u; k++, d_warm++) d_sin[d_warm] = (int16_t)sine_calc(d_warm << 20); }
    else { d_curve(32u); d_warm += 32u; }
}
static void engine_d(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k, s, pw = 0, wtot = 0, dbud;
    int32_t choir, swell, harm, ghost, relw, thr, n0 = d_nrm, ns;
#ifdef D_DBG
    uint32_t d_dbg_now = 0;
#endif
    if (n > 256u) n = 256u;
    /* A choir's level wavers by itself (every band comes and goes), and four notes of it lay 4 dB over what the way out
     * holds, so the leveller there was at it all the time: heard, a hand that never leaves the fader. A chord is now
     * made no louder than one note here, by how many sing (the sum of what each note and its sections give, in power):
     * that does not follow the crests, it only knows how many there are */
    for (v = 0; v < NV; v++) if (voice[v].eng == 3u && (voice[v].amp || voice[v].gate)) {
        uint32_t a = (uint32_t)(voice[v].amp >> 8) * 1024u / 11430u, e = 1024u;   /* (a key at full velocity is 11430: a, Q10, is of that) */
        for (s = 0; s < 3u; s++) { int32_t l = ((dg[2] - (int32_t)s * 10240) * 8) / 3; l = l < 0 ? 0 : l > 32768 ? 32768 : l; e += (uint32_t)((l >> 5) * (l >> 5)) / 3260u; }   /* HARMONY: each to 0.7, of the note's 1.56 */
        e += (uint32_t)((dg[3] >> 5) * (dg[3] >> 5)) / 7890u;        /* GHOST: to 0.45 */
        pw += (a * a >> 10) * e >> 10;
    }
    { int32_t t = (int32_t)(1048576u / (g_isqrt(pw < 1024u ? 1024u : pw) | 1u)); d_nrm += (t - d_nrm) >> 3; }
    ns = (d_nrm - n0) / (int32_t)n;
    dg[0] += ((int32_t)(p_dchoir * 2048u) - dg[0]) / 4;
    dg[1] += ((int32_t)(p_dswell * 2048u) - dg[1]) / 4;
    dg[2] += ((int32_t)(p_dharm * 2048u) - dg[2]) / 4;
    dg[3] += ((int32_t)(p_dghost * 2048u) - dg[3]) / 4;
    choir = dg[0]; swell = dg[1]; harm = dg[2]; ghost = dg[3];
    relw = 230 + ((choir * 655) >> 15);         /* half a band's width over its pitch, Q16: 0.35 .. 1.35 % (never one voice alone: that is an organ) */
    thr = 666 + (int32_t)p_dthroat * 45;        /* THROAT: 0.65 .. 1.35 */
    for (k = 0; k < 2u; k++) {                  /* where each throat is between the vowels */
        int32_t pos;
        if (!(rnd() & 255u)) dmt[k] = (int32_t)(rnd() >> 16) - 32768;   /* a new place to wander to, every 1.5 s or so */
        dmv[k] += (dmt[k] - dmv[k]) >> 8;
        pos = (int32_t)p_dvowel * 32 + ((dmv[k] * (int32_t)p_dmove) >> 10);   /* 256 a vowel; MOVE 16: two vowels either way */
        pos = pos < 0 ? 0 : pos > 1023 ? 1023 : pos;
        dpp[k] = dready ? dpp[k] + ((pos - dpp[k] + 4) >> 3) : pos;
    }
    if (d_warm < 4096u + 2u * DEN) return;      /* (its tables are not made yet: the first tenth of a second after power-on) */
    d_curve(64u);                               /* both curves anew every 23 ms */
    dready = 1;
#ifdef DRONE_PLUGIN
    dbud = D_BUDGET;
#else
    {                                           /* the guard: 14 bands less for every note another engine plays, and by its steps to a third; never under 8 */
        static const uint16_t ECO_Q[5] = {256, 192, 144, 108, 80};
        uint32_t o = g_oth(3u) * 14u;
        dbud = o + 10u < D_BUDGET ? D_BUDGET - o : 10u;
        dbud = (dbud * ECO_Q[g_eco > 4u ? 4u : g_eco]) >> 8;
        if (dbud < 8u) dbud = 8u;
    }
#endif
    for (v = 0; v < NV; v++) if (voice[v].eng == 3u && (voice[v].amp || voice[v].gate)) wtot += (uint32_t)(voice[v].amp >> 12) + 16u;
    for (v = 0; v < NV; v++) {
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16), na = 0, sum = 0, rms, share, cnt;
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, lvs[6];
        if (voice[v].eng != 3u) continue;
        if (!amp && !g) { for (k = 0; k < DNC; k++) { dv[v].st[k] = 0; dv[v].ci[k] = dv[v].cq[k] = 0; } continue; }
        share = dbud * ((uint32_t)(amp >> 12) + 16u) / wtot;   /* this note's part of the bands (a note alone: all) */
        if (share < D_MIN) share = D_MIN;
        for (i = 0, cnt = 0; i < DNC; i++) {    /* the first of D_PRI that cost something, as many as its part: one not begun
                                                 * yet counts, one that turned out too soft to play (below) does not */
            k = D_PRI[i];
            d_allow[k] = cnt < share;
            if (k >= 40u && (k < 70u ? harm - (int32_t)((k - 40u) / 10u) * 10240 <= 0 : ghost <= 0)) continue;   /* (a section that is off) */
            if (cnt < share && (!dv[v].st[k] || dv[v].ci[k] || dv[v].cq[k])) cnt++;
        }
        for (k = 0; k < NOSC; k++) {            /* DRIFT: as the swarm's oscillators wander (the whole note) */
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
        }
        base = (uint32_t)((int64_t)base + (((int64_t)base * (voice[v].wp[0] * drift)) >> 26));
        for (s = 0; s < 6u; s++) {              /* each section: where it sings, how loud; each band: where it is, what the throat makes of it */
            uint32_t pit = base, dvs = (uint32_t)(((thr * D_SIZE[s]) >> 10) * 18261) >> 10;
            int32_t lvl = 32768;
            if (s == 1u) { pit = base >> 1; lvl = 24576; }
            else if (s == 5u) { pit = base << 1; lvl = (ghost * 14746) >> 15; }   /* GHOST: to 0.45 */
            else if (s >= 2u) {                 /* HARMONY: one more every five steps, each in over six; to 0.7 */
                uint32_t h = s - 2u, to;
                lvl = ((harm - (int32_t)h * 10240) * 8) / 3;
                lvl = lvl < 0 ? 0 : lvl > 32768 ? 32768 : lvl;
                lvl = (lvl * 22938) >> 15;
                if (!(rnd() & 1023u)) dht[v][h] = (uint8_t)(1u + (((rnd() >> 8) * 7u) >> 24));
                to = MODEL_R[NMODEL - 1u][dht[v][h] & 7u];
                dhc[v][h] = dhc[v][h] ? dhc[v][h] + (uint32_t)((int32_t)(to - dhc[v][h]) >> 5) : to;   /* (a glide of 0.2 s) */
                pit = (uint32_t)(((uint64_t)base * dhc[v][h]) >> 16);
            }
            if (!(rnd() & 511u)) dv[v].dzt[s] = (int32_t)(((rnd() >> 17) * (uint32_t)swell) >> 15);   /* SWELL: every 3 s somewhere else */
            if (dv[v].dzt[s] > swell) dv[v].dzt[s] = swell;
            dv[v].dz[s] += (dv[v].dzt[s] - dv[v].dz[s]) >> 8;
            lvs[s] = 32768 - dv[v].dz[s];
            lvs[s] += (int32_t)(((int64_t)lvs[s] * swell * 3) >> 18);   /* (fewer sing at once: each louder, to 1.4) */
            for (k = D_OFS[s]; k < D_OFS[s + 1u]; k++) {
                uint32_t c = k - D_OFS[s], m, ix, wide = 0;
                uint64_t f;
                int32_t e;
                if (s == 0u) { m = c < 20u ? c + 1u : 2u * c - 18u; wide = c >= 20u; }   /* 1 .. 20, then every other to 44 */
                else if (s == 1u) m = 2u * c + 1u;                                      /* (of half the note: 1, 3 .. 15) */
                else if (s == 5u) m = c + 1u;
                else { m = c < 8u ? c + 1u : 2u * c - 6u; wide = c >= 8u; }             /* 1 .. 8, 10, 12 */
                f = (uint64_t)pit * m;
                if (!lvl || f > 584000000u || !d_allow[k]) {   /* (over 6 kHz, or more than this note may have: left out; one that sounded goes out over a block, not at once) */
                    d_a[k] = 0;
                    if (dv[v].st[k] > 1u && (dv[v].ci[k] || dv[v].cq[k])) { dv[v].di[k] = dv[v].dq[k] = 0; d_act[na++] = (uint8_t)k; }
                    else { dv[v].st[k] = 0; dv[v].ci[k] = dv[v].cq[k] = 0; }
                    continue;
                }
                ix = (uint32_t)f / dvs;         /* where on the curve, Q8 */
                if (ix >= (DEN - 1u) * 256u) e = denv[D_TAB[s]][DEN - 1u];
                else e = denv[D_TAB[s]][ix >> 8] + ((((int32_t)denv[D_TAB[s]][(ix >> 8) + 1u] - (int32_t)denv[D_TAB[s]][ix >> 8]) * (int32_t)(ix & 255u)) >> 8);
                if (wide) e = (e * 181) >> 7;   /* (it stands for two) */
                if (f > 511000000u) e = e * (int32_t)((584000000u - (uint32_t)f) >> 12) / 17822;   /* (fading from 5.25 kHz) */
                e = (int32_t)(((int64_t)e * lvl) >> 15);
                if (s < 2u) sum += (uint32_t)((e >> 4) * (e >> 4));   /* (as loud whatever SWELL does: it is measured before) */
                d_a[k] = (int32_t)(((int64_t)e * lvs[s]) >> 15);
                if (!dv[v].st[k]) dv[v].st[k] = 1u;   /* (new: see below) */
                else dv[v].st[k] = (uint32_t)f | 2u;
                d_act[na++] = (uint8_t)k;
                { uint32_t bw = (uint32_t)(((uint64_t)(uint32_t)f * (uint32_t)relw) >> 16) + (wide ? pit >> 2 : 0u) + ((uint32_t)f > 146000000u ? ((uint32_t)f - 146000000u) >> 6 : 0u), w, a, gq, r = rnd();   /* (over 1.5 kHz wider still: breath, not tones) */
                  int32_t ni = (int32_t)(int16_t)r * 4096, nq = (int32_t)(int16_t)(r >> 16) * 4096;
                  w = (uint32_t)(((uint64_t)bw * 105414357u) >> 32);
                  a = 65536u - 0xFFFFFFFFu / (65536u + w);
                  if (a < 8u) a = 8u;
                  gq = g_isqrt(((131072u - a) << 14) / a) * 2u;   /* what makes it as loud whatever the width, Q8 */
                  if (dv[v].st[k] == 1u) {      /* a band that begins: its noises where they might be, not at nothing */
                      dv[v].si[k] = ni / (int32_t)((gq >> 8) | 1u); dv[v].sq[k] = nq / (int32_t)((gq >> 8) | 1u);
                      dv[v].st[k] = (uint32_t)f | 2u;
                  } else {
                      dv[v].si[k] += (int32_t)(((int64_t)(ni - dv[v].si[k]) * a) >> 16);
                      dv[v].sq[k] += (int32_t)(((int64_t)(nq - dv[v].sq[k]) * a) >> 16);
                  }
                  dv[v].di[k] = (int32_t)(((int64_t)dv[v].si[k] * gq) >> 8);   /* (kept here till the levels are known) */
                  dv[v].dq[k] = (int32_t)(((int64_t)dv[v].sq[k] * gq) >> 8);
                }
            }
        }
        rms = g_isqrt(sum) | 1u;
        for (i = 0, s = 0; i < na; i++) {       /* together always as loud (the note's own two sections; the others add) */
            int32_t a, t;
            k = d_act[i];
            a = (int32_t)((uint32_t)(d_a[k] >> 4) * 19661u / rms);
            if (a > 40000) a = 40000;
            if (a < 64 && !dv[v].ci[k] && !dv[v].cq[k]) continue;   /* (50 dB under the rest and silent: not played) */
            d_act[s++] = (uint8_t)k;
            t = (int32_t)(((int64_t)dv[v].di[k] * a) >> 19);
            t = t > 15000000 ? 15000000 : t < -15000000 ? -15000000 : t;
            if (!t && dv[v].ci[k] > -(int32_t)n && dv[v].ci[k] < (int32_t)n) dv[v].ci[k] = 0;   /* (what the division below leaves: with it a band
                                                 * that went out stayed in the list for good, at nothing, and cost what a sounding one does) */
            dv[v].di[k] = (t - dv[v].ci[k]) / (int32_t)n;
            t = (int32_t)(((int64_t)dv[v].dq[k] * a) >> 19);
            t = t > 15000000 ? 15000000 : t < -15000000 ? -15000000 : t;
            if (!t && dv[v].cq[k] > -(int32_t)n && dv[v].cq[k] < (int32_t)n) dv[v].cq[k] = 0;
            dv[v].dq[k] = (t - dv[v].cq[k]) / (int32_t)n;
        }
        na = s;
#ifdef D_DBG
        d_dbg_now += na;
#endif
        for (i = 0; i < n; i++) {
            int32_t b[3] = {0, 0, 0}, l, r;
            uint32_t w;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            for (w = 0; w < na; w++) {
                uint32_t ph;
                k = d_act[w];
                ph = dv[v].ph[k] += dv[v].st[k];
                dv[v].ci[k] += dv[v].di[k]; dv[v].cq[k] += dv[v].dq[k];
                b[d_bus[k]] += ((d_sin[((ph >> 20) + 1024u) & 4095u] * (dv[v].ci[k] >> 8)) >> 15) + ((d_sin[ph >> 20] * (dv[v].cq[k] >> 8)) >> 15);
            }
            l = b[1] + ((b[0] * 23170) >> 15); r = b[2] + ((b[0] * 23170) >> 15);
            { int32_t gn = (D_GAIN * ((n0 + ns * (int32_t)i) >> 4)) >> 11; l = (l * gn) >> 8; r = (r * gn) >> 8; }
            l = l > 60000 ? 60000 : l < -60000 ? -60000 : l; r = r > 60000 ? 60000 : r < -60000 ? -60000 : r;
            out[2u * i] += (((l * (amp >> 8)) >> 15) * vol) >> 15;
            out[2u * i + 1u] += (((r * (amp >> 8)) >> 15) * vol) >> 15;
        }
        voice[v].amp = amp;
    }
#ifdef D_DBG
    d_dbg_sum += d_dbg_now; if (d_dbg_now > d_dbg_max) d_dbg_max = d_dbg_now;
    if (++d_dbg_blk % 345u == 0u) { fprintf(stderr, "choir bands: mean %u max %u\n", d_dbg_sum / 345u, d_dbg_max); d_dbg_sum = d_dbg_max = 0; }
#endif
}

/* ---- engine E, LYR (with two dots over the Y): after the SOMA LYRA-8's plan (not its circuit). Eight voices, each tuned where you like and
 * started by its own key (the white keys: eight sensors, twice over); no scale. The voices sit in pairs; a pair's
 * pitch is pushed by the pair next to it (1-2 by 3-4 and back, 5-6 by 7-8 and back), or by everything that comes
 * out (SOURCE). Then two delay lines that feed each other, their times swung by two slow oscillators taken
 * together (the sum for one line, the product for the other).
 * SHARP: the wave, from a triangle to nearly a square
 * FM: how far a pair is pushed (to three times its own pitch either way)
 * TIME: the delay, 20 ms .. 0.73 s (the second line 0.62 of it); it glides, so turning it bends what rings
 * FEEDBK: each line into the other; at the top it sustains itself
 * SOURCE (MORE): the neighbour pair .. the whole output
 * DRIVE (ALGORITHM, in place of DOOM here) and DIST: what comes out of the delay, turned up to forty times into a
 *   clipper that is not the same both ways (even harmonics too), a little duller after; DIST is how much of it
 *   against the clean sound
 * MIX, RATE, DEPTH (the ENV page): the delay's level; the two oscillators' speed, 0.05 .. 20 Hz; how far they swing it */
#define NE 8u
#define E_INC0 25480400u                        /* C4: at OCT -2 the first voice is C2, as the other engines' C key */
#define E_GATE 2500                             /* a voice: eight of them fill the level */
#define E_DLN 16384u                            /* a line: 0.74 s at half the rate */
static volatile uint32_t p_esharp, p_efm, p_etime, p_efb, p_esrc, p_emix, p_erate, p_edepth, p_edrive, p_edist, e_gate;
static volatile int32_t p_etune[NE];            /* 1/4096 semitone over C4, the octave in it */
static int16_t e_dl[2][E_DLN] FX_POOL;
static uint32_t e_ph[NE], e_cur[NE], e_w, e_par, e_la, e_lb;
static int32_t e_amp[NE], e_last[NE], e_wp[NE], e_tp[NE], e_sh, e_fm, e_src, e_mix, e_fb, e_dp;
static int32_t e_d[2] = {441 << 8, 273 << 8}, e_y[2], e_yp[2], e_f[2], e_hp[2], e_inh, e_tot, e_dc[2], e_pdc[4], e_dr, e_dm, e_dlp[2];
static const uint16_t E_TIME[NAMT] = {441, 552, 691, 865, 1083, 1355, 1696, 2123, 2658, 3327, 4164, 5212, 6524, 8167, 10222, 12796, 16000};
static const uint32_t E_RATE[NAMT] = {4870, 7081, 10295, 14969, 21765, 31647, 46014, 66905, 97279, 141444, 205660, 299030, 434789, 632184, 919195, 1336510, 1943285};
static uint32_t e_sensor(uint32_t note)         /* the white keys, eight in a row: F3 is the first */
{
    static const int8_t W[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
    int32_t w = W[note % 12u];
    return w < 0 ? 255u : (note / 12u * 7u + (uint32_t)w + 1u) & 7u;
}
static inline int32_t e_sat(int32_t x)          /* to +-11000, gently: eight voices lean on it */
{
    int32_t x3;
    x = x > 16500 ? 16500 : x < -16500 ? -16500 : x;
    x3 = (((x * x) >> 15) * x) >> 15;
    return x - ((x3 * 43080) >> 15);
}
static inline int32_t e_tri(uint32_t ph) { int32_t x = (int32_t)ph >> 15; return (x < 0 ? -x : x) - 32768; }

static void engine_e(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t i, k, on = 0, rate = E_RATE[p_erate % NAMT];
    int32_t g, idx, fb, depth, dt[2], gate = (int32_t)e_gate, dg, dbias, dmk, dmx;
    e_sh += ((int32_t)(p_esharp * 2048u) - e_sh) / 4;
    e_fm += ((int32_t)(p_efm * 2048u) - e_fm) / 4;
    e_src += ((int32_t)(p_esrc * 2048u) - e_src) / 4;
    e_mix += ((int32_t)(p_emix * 2048u) - e_mix) / 4;
    e_fb += ((int32_t)(p_efb * 2048u) - e_fb) / 4;
    e_dp += ((int32_t)(p_edepth * 2048u) - e_dp) / 4;
    e_dr += ((int32_t)(p_edrive * 2048u) - e_dr) / 4;
    e_dm += ((int32_t)(p_edist * 2048u) - e_dm) / 4;
    dg = 256 + ((((e_dr >> 2) * (e_dr >> 2)) >> 11) * 39 >> 7);   /* Q8: 1 .. 40, squared */
    dbias = (e_dr * 2400) >> 15;
    dmk = 32768 - ((e_dr * 8192) >> 15);        /* (flattened, it is louder: to 0.75) */
    dmx = e_dr ? e_dm : 0;
    g = 4096 + ((e_sh * 28672) >> 15);          /* the triangle, one to eight times over, into a soft clip */
    idx = ((e_fm * e_fm) >> 15) * 3;            /* (squared: the gentle end has room) */
    fb = (e_fb * 36045) >> 15;                  /* to 1.1 */
    depth = (((e_dp * e_dp) >> 15) * 13107) >> 15;   /* to 0.4 of the time */
    dt[0] = (int32_t)E_TIME[p_etime % NAMT] << 8;
    dt[1] = (dt[0] >> 8) * 159;
    for (k = 0; k < NE; k++) {                  /* once a block: where each voice is */
        uint32_t t;
        if (!(rnd() & 127u)) e_tp[k] = (int32_t)(rnd() >> 16) - 32768;
        e_wp[k] += (e_tp[k] - e_wp[k]) >> 7;
        t = (uint32_t)(((uint64_t)E_INC0 * pitch_q16(p_etune[k] + ((e_wp[k] * drift * 33) >> 15))) >> 16);
        t = (uint32_t)(((uint64_t)t * scale) >> 16);
        e_cur[k] = e_cur[k] ? (uint32_t)((int32_t)e_cur[k] + ((int32_t)t - (int32_t)e_cur[k]) / 2) : t;
        if (e_amp[k] || (gate >> k & 1)) on |= 1u << k; else e_last[k] = 0;
    }
    for (i = 0; i < n; i++) {
        int32_t ps[4], a = 0, b = 0, mono, l, r, mt = e_tot * 6, w0, w1;
        ps[0] = ((e_last[0] + e_last[1])  * 29) >> 2; ps[1] = ((e_last[2] + e_last[3])  * 29) >> 2;   /* (a pair at full level: +-1) */
        ps[2] = ((e_last[4] + e_last[5])  * 29) >> 2; ps[3] = ((e_last[6] + e_last[7])  * 29) >> 2;
        for (k = 0; k < 4u; k++) { e_pdc[k] += (ps[k] - e_pdc[k]) >> 10; ps[k] -= e_pdc[k]; }   /* (only what moves pushes: a voice pushed to a standstill would hold its neighbour there) */
        for (k = 0; k < NE; k++) {
            int32_t m, y, y3, tg;
            if (!(on >> k & 1u)) continue;
            m = ps[(k >> 1) ^ 1u];
            m += ((mt - m) * (e_src >> 3)) >> 12;
            m = m > 32767 ? 32767 : m < -32767 ? -32767 : m;
            m = (m * (idx >> 2)) >> 13;         /* Q15: to +-3 */
            e_ph[k] += (uint32_t)((int32_t)e_cur[k] + (int32_t)(((int64_t)(int32_t)e_cur[k] * m) >> 15));
            y = (e_tri(e_ph[k]) * g) >> 12;
            y = y > 49151 ? 49151 : y < -49151 ? -49151 : y;
            y3 = ((((y >> 1) * (y >> 1)) >> 13) * y) >> 15;
            y -= (y3 * 4855) >> 15;
            tg = (gate >> k & 1) ? E_GATE << 8 : 0;
            if (e_amp[k] < tg) { e_amp[k] += att; if (e_amp[k] > tg) e_amp[k] = tg; }
            else if (e_amp[k] > tg) { e_amp[k] -= rel; if (e_amp[k] < tg) e_amp[k] = tg; }
            y = (y * (e_amp[k] >> 8)) >> 15;
            e_last[k] = y;
            if (k & 1u) b += y; else a += y;
        }
        mono = a + b;
        if (e_par ^= 1u) {                      /* the lines run at half the rate */
            int32_t la, lb, h[2], in = (((e_inh + mono) >> 1) * (32768 - ((fb * 24576) >> 15))) >> 15;   /* (a held tone goes round and adds up: less of it in, the more comes back) */
            uint32_t c;
            e_la += rate * 2u; e_lb += (uint32_t)(((uint64_t)rate * 81007u) >> 16);
            la = e_tri(e_la); lb = e_tri(e_lb);
            h[0] = (la + lb) >> 1; h[1] = (la * lb) >> 15;
            for (c = 0; c < 2u; c++) {
                int32_t d, p0, p1, y;
                uint32_t pos;
                e_d[c] += (dt[c] - e_d[c]) >> 11;
                d = e_d[c] + (int32_t)(((int64_t)e_d[c] * ((h[c] * depth) >> 15)) >> 15);
                d = d < (16 << 8) ? (16 << 8) : d > (int32_t)((E_DLN - 4u) << 8) ? (int32_t)((E_DLN - 4u) << 8) : d;
                pos = (e_w << 8) - (uint32_t)d;
                p0 = e_dl[c][(pos >> 8) & (E_DLN - 1u)]; p1 = e_dl[c][((pos >> 8) + 1u) & (E_DLN - 1u)];
                y = p0 + (((p1 - p0) * (int32_t)(pos & 255u)) >> 8);
                e_yp[c] = e_y[c]; e_y[c] = y;
                e_hp[c] += (y - e_hp[c]) >> 9;  /* (nothing standing may go round: the loop would hold it) */
                e_f[c] += (y - e_hp[c] - e_f[c]) >> 1;   /* each time round, duller */
            }
            e_dl[0][e_w] = (int16_t)e_sat(in + ((e_f[1] * fb) >> 15));
            e_dl[1][e_w] = (int16_t)e_sat(in + ((e_f[0] * fb) >> 15));
            e_w = (e_w + 1u) & (E_DLN - 1u);
            w0 = (e_yp[0] + e_y[0]) >> 1; w1 = (e_yp[1] + e_y[1]) >> 1;
        } else { e_inh = mono; w0 = e_y[0]; w1 = e_y[1]; }
        l = mono - (b >> 2) + ((w0 * (e_mix >> 3)) >> 12);
        r = mono - (a >> 2) + ((w1 * (e_mix >> 3)) >> 12);
        e_dc[0] += (l - e_dc[0]) >> 10; e_dc[1] += (r - e_dc[1]) >> 10;
        e_tot = (l - e_dc[0] + r - e_dc[1]) >> 1;
        l = e_sat(l - e_dc[0]); r = e_sat(r - e_dc[1]);
        if (dmx) {
            int32_t d0 = l * dg >> 8, d1 = r * dg >> 8;
            d0 = d0 > 60000 ? 60000 : d0 < -60000 ? -60000 : d0; d1 = d1 > 60000 ? 60000 : d1 < -60000 ? -60000 : d1;
            d0 = ((e_sat(d0 + dbias) - e_sat(dbias)) * dmk) >> 15; d1 = ((e_sat(d1 + dbias) - e_sat(dbias)) * dmk) >> 15;
            e_dlp[0] += (d0 - e_dlp[0]) >> 1; e_dlp[1] += (d1 - e_dlp[1]) >> 1;
            l += ((e_dlp[0] - l) * (dmx >> 3)) >> 12; r += ((e_dlp[1] - r) * (dmx >> 3)) >> 12;
        }
        out[2u * i] += (l * vol) >> 15;
        out[2u * i + 1u] += (r * vol) >> 15;
    }
}

/* ---- engine F, NTRON: after the Behringer Neutron's plan (not its circuit). Two oscillators a note, their wave
 * anywhere between a sine, a triangle, a saw, a square and a narrow pulse; all the notes into one filter (12 dB,
 * low-pass to band-pass to high-pass, it rings and at the top nearly sings by itself), then an overdrive.
 * SHAPE: both oscillators' wave        DETUNE: the second against the first, to 4 Hz (a beat, not cents)
 * CUTOFF: 30 Hz .. 10 kHz              RESO: the filter's peak
 * OSC 2 (MORE): the second oscillator's interval: an octave down .. two octaves up
 * DRIVE (ALGORITHM, in place of DOOM here): the overdrive after the filter
 * MODE, RATE, DEPTH, NOISE (the ENV page): low / band / high; the slow oscillator on the cutoff, 0.05 .. 20 Hz,
 *   to three octaves either way; noise into the filter with the oscillators
 * SYNC, PWM, SPEED (the LFO page): SYNC: the second oscillator starts over each time the first does, and is tuned
 *   up to two octaves higher the further it is turned (the sweep); PWM: the square's and the pulse's width swung
 *   by an oscillator of its own (to 0.4 of the cycle either way, never narrower than a twentieth), SPEED: how fast */
#define F_GAIN 24                               /* Q4 (levels: set by measurement) */
static volatile uint32_t p_fshape, p_fdet, p_fcut = 16, p_fres, p_fmode, p_frate, p_fdepth, p_fnoise, p_fint = 2, p_fdrive, p_fsync, p_fpwm, p_fpwr;
static uint32_t f_ph[NV][2], f_lfo, f_pwl, f_w = 0x80000000u;
static int32_t f_sy, f_pd;
static int32_t f_sh, f_ct = 16384, f_rs, f_md, f_dp, f_nz, f_dr, f_fc = 2000, f_lp[2], f_bp[2], f_dlp[2], f_dc[2], f_ing = 32768;
static const uint16_t F_COEF[34] = {70, 84, 101, 121, 145, 174, 208, 250, 299, 359, 430, 516, 618, 741, 889, 1066, 1278, 1532, 1837, 2203, 2641, 3167, 3796, 4551, 5454, 6537, 7832, 9381, 11231, 13438, 16062, 19173, 22840, 22853};   /* 2 sin(pi f / 88200), Q15: 30 Hz .. 10 kHz */
static const uint32_t F_INT[7] = {32768, 49097, 65536, 98193, 131072, 196386, 262144};   /* Q16: -12, -5, 0, +7, +12, +19, +24 semitones */
static inline int32_t f_saw(uint32_t ph, uint32_t inc)   /* -32768..32767, its step rounded off (no aliasing to speak of) */
{
    int32_t s = (int32_t)(ph >> 16) - 32768, x;
    uint32_t d = (inc >> 14) + 1u;
    if (!inc) return s;                         /* (just started over by SYNC: the step is not a whole one) */
    if (ph < inc) { x = (int32_t)(((ph >> 14) << 15) / d); if (x > 32767) x = 32767; s -= 2 * x - ((x * x) >> 15) - 32768; }
    else if (ph > 0u - inc) { x = (int32_t)((((0u - ph) >> 14) << 15) / d); if (x > 32767) x = 32767; s -= ((x * x) >> 15) - 2 * x + 32768; }
    return s;
}
static inline int32_t f_wave(uint32_t ph, uint32_t inc, uint32_t seg, int32_t fr, uint32_t w)   /* fr: 0..8192 of the way to the next wave */
{
    int32_t a, b;
    if (seg == 0u) { a = sine(ph); b = e_tri(ph + 0x40000000u); }
    else if (seg == 1u) { a = e_tri(ph + 0x40000000u); b = f_saw(ph + 0x80000000u, inc); }
    else if (seg == 2u) { a = f_saw(ph + 0x80000000u, inc); b = ((f_saw(ph + w, inc) - f_saw(ph, inc)) * 19661) >> 15; }
    else return ((f_saw(ph + w, inc) - f_saw(ph, inc)) * 19661) >> 15;   /* the pulse */
    return a + (((b - a) * fr) >> 13);
}
static void engine_f(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, c, inc[NV][2], on = 0, seg, det = (p_fdet * p_fdet * 97391u) >> 6, itv = F_INT[p_fint % 7u];
    int32_t fr, q, fct, fstep, pos, dg, dbias, dmk, dmx, md, nz, amp[NV], g[NV], wstep;
    uint32_t sync = p_fsync != 0u, wt;
    int64_t w64;
    if (n > 256u) n = 256u;
    f_sh += ((int32_t)(p_fshape * 1024u) - f_sh) / 4;
    f_ct += ((int32_t)(p_fcut * 1024u) - f_ct) / 4;
    f_rs += ((int32_t)(p_fres * 2048u) - f_rs) / 4;
    f_md += ((int32_t)(p_fmode * 2048u) - f_md) / 4;
    f_dp += ((int32_t)(p_fdepth * 2048u) - f_dp) / 4;
    f_nz += ((int32_t)(p_fnoise * 2048u) - f_nz) / 4;
    f_dr += ((int32_t)(p_fdrive * 2048u) - f_dr) / 4;
    f_sy += ((int32_t)(p_fsync * 2048u) - f_sy) / 4;
    f_pd += ((int32_t)(p_fpwm * 2048u) - f_pd) / 4;
    seg = (uint32_t)f_sh >> 13; fr = f_sh & 8191;
    if (seg > 3u) { seg = 3u; fr = 8192; }
    if (sync) itv = (uint32_t)(((uint64_t)itv * pitch_q16(f_sy * 3)) >> 16);   /* SYNC: to 24 semitones over the interval */
    f_pwl += E_RATE[p_fpwr % NAMT] * n;
    w64 = (seg == 3u ? 0x80000000ll - (int64_t)fr * 209715 : 0x80000000ll) + (int64_t)sine(f_pwl) * ((f_pd * 52429) >> 15);   /* the pulse: half .. a tenth, and PWM */
    wt = (uint32_t)(w64 < 214748365ll ? 214748365ll : w64 > 4080218931ll ? 4080218931ll : w64);
    wstep = (((int32_t)(wt >> 4) - (int32_t)(f_w >> 4)) / (int32_t)n) * 16;
    q = 32768 - f_rs; q = (int32_t)(((int64_t)q * q) >> 15); q = ((q * 28836) >> 14) + 1100;   /* 1.8 .. 0.034: the peak to 30 times */
    f_lfo += E_RATE[p_frate % NAMT] * n;
    pos = f_ct + ((sine(f_lfo) * ((((f_dp * f_dp) >> 15) * 12288) >> 15)) >> 15);   /* a step: a quarter of an octave */
    pos = pos < 0 ? 0 : pos > 33791 ? 33791 : pos;
    fct = (int32_t)F_COEF[pos >> 10] + ((((int32_t)F_COEF[(pos >> 10) + 1] - (int32_t)F_COEF[pos >> 10]) * (pos & 1023)) >> 10);
    fstep = (fct - f_fc) / (int32_t)n;
    dg = 256 + ((((f_dr >> 2) * (f_dr >> 2)) >> 11) * 39 >> 7);   /* Q8: 1 .. 40, squared */
    dbias = (f_dr * 2400) >> 15;
    dmk = 32768 - ((f_dr * 8192) >> 15);
    dmx = f_dr > 4096 ? 32768 : f_dr * 8;
    md = f_md;
    nz = (f_nz * f_nz) >> 15;
    for (v = 0; v < NV; v++) {                  /* once a block: where each oscillator is */
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16), k;
        amp[v] = voice[v].amp; g[v] = voice[v].gate << 8;
        if (voice[v].eng != 5u || (!amp[v] && !g[v])) continue;
        on |= 1u << v;
        for (k = 0; k < 2u; k++) {
            uint32_t t = k ? (uint32_t)(((uint64_t)base * itv) >> 16) + det : base;
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
            t += (uint32_t)(int32_t)(((int64_t)t * (voice[v].wp[k] * drift)) >> 26);
            inc[v][k] = t > 0x30000000u ? 0x30000000u : t < 16384u ? 16384u : t;
        }
    }
    if (!on && !f_lp[0] && !f_lp[1] && !f_bp[0] && !f_bp[1]) { f_fc = fct; f_w = wt; return; }
    for (i = 0; i < n; i++) {
        int32_t x[2] = {0, 0}, at = 0;
        f_fc += fstep; f_w += (uint32_t)wstep;
        for (v = 0; v < NV; v++) {
            int32_t o1, o2, a;
            uint32_t p1, p2, i2;
            if (!(on >> v & 1u)) continue;
            if (amp[v] < g[v]) { amp[v] += att; if (amp[v] > g[v]) amp[v] = g[v]; }
            else if (amp[v] > g[v]) { amp[v] -= rel; if (amp[v] < g[v]) amp[v] = g[v]; }
            a = amp[v] >> 8; at += a;
            p1 = f_ph[v][0] + inc[v][0]; p2 = f_ph[v][1] + inc[v][1]; i2 = inc[v][1];
            if (sync && p1 < inc[v][0]) {       /* the first has just started over: the second from there too */
                p2 = (uint32_t)(((uint64_t)i2 * (((p1 >> 14) << 15) / ((inc[v][0] >> 14) + 1u))) >> 15);
                i2 = 0;
            }
            f_ph[v][0] = p1; f_ph[v][1] = p2;
            o1 = f_wave(p1, inc[v][0], seg, fr, f_w);
            o2 = f_wave(p2, i2, seg, fr, f_w);
            x[0] += (((o1 * 20 + o2 * 12) >> 5) * a) >> 15;   /* the first leans left, the second right */
            x[1] += (((o1 * 12 + o2 * 20) >> 5) * a) >> 15;
        }
        if (nz) { at = (at > 32768 ? 32768 : at) * nz >> 15; x[0] += (((int32_t)(rnd() >> 16) - 32768) * at) >> 15; x[1] += (((int32_t)(rnd() >> 16) - 32768) * at) >> 15; }
        for (c = 0; c < 2u; c++) {
            int32_t in = (int32_t)(((int64_t)x[c] * f_ing) >> 15), hp = 0, lp = f_lp[c], bp = f_bp[c], y, k2;
            for (k2 = 0; k2 < 2; k2++) {        /* twice a frame: it stays stable up to 10 kHz */
                hp = in - lp - (int32_t)(((int64_t)bp * q) >> 15);
                bp += (int32_t)(((int64_t)hp * f_fc) >> 15);
                bp = bp > 400000 ? 400000 : bp < -400000 ? -400000 : bp;
                lp += (int32_t)(((int64_t)bp * f_fc) >> 15);
            }
            f_lp[c] = lp; f_bp[c] = bp;
            y = md < 16384 ? lp + (int32_t)(((int64_t)(bp - lp) * md) >> 14) : bp + (int32_t)(((int64_t)(hp - bp) * (md - 16384)) >> 14);
            y = y > 120000 ? 120000 : y < -120000 ? -120000 : y;
            y = (y * F_GAIN) >> 4;
            y = e_sat(y >> 1) << 1;             /* (the clean way: bent only near the top) */
            if (dmx) {
                int32_t d = y * dg >> 8;
                d = d > 60000 ? 60000 : d < -60000 ? -60000 : d;
                d = ((e_sat(d + dbias) - e_sat(dbias)) * dmk) >> 15;
                f_dlp[c] += (d - f_dlp[c]) >> 1;
                y += ((f_dlp[c] - y) * (dmx >> 3)) >> 12;
            }
            f_dc[c] += (y - f_dc[c] + 256) >> 9;
            out[2u * i + c] += ((y - f_dc[c]) * vol) >> 15;
        }
    }
    f_fc = fct; f_w = wt;
    f_ing = 9830 + ((q * 12743) >> 15);         /* the more it rings, the less goes in: 1 .. 0.31 */
    for (v = 0; v < NV; v++) if (on >> v & 1u) voice[v].amp = amp[v];
}

/* ---- engine G, OBJECT: things that are struck and rubbed. Every note is eight modes of a body (resonators: two
 * poles each, so they ring by themselves and answer to whatever is done to them), and something done to it.
 * BODY: a gong (its modes wide apart and out of tune with each other, the octave among them), a cymbal, a singing bowl (its modes in pairs a hair apart: they beat), a waterphone (its rods'
 *   pitches swim, as the water moves), a long wire (stiff: its overtones run sharp). One or another, nothing between
 *   (between two, the pitch would wander off the key)
 * EXCITE: a rub (a rubber ball dragged over it: it sticks and slips some tens of times a second, never quite
 *   evenly, and that pitch slides), a bow (friction that feeds on the body's own motion: one of its modes starts
 *   to sing, and which one can change), a scrape (grit). Nothing is struck
 * PRESS: how hard: what of the high modes is woken; the ball's and the bow's pressure (hard: lower and rougher,
 *   the low modes; light: the high ones); how dense the scrape
 * DAMP: how long the body rings        SCALE (MORE): its size: two octaves either way
 * ATTACK: how fast the rub, the bow and the scrape come. RELEASE: how fast a hand damps it */
#define GM 8u
#define NBODY 5u
#define G_GAIN 13                               /* Q4 (levels: set by measurement) */
#define G_FULL 2926080                          /* a gate of velocity 127, << 8 */
#define G_RUB 8                                 /* (shifts: set by measurement) */
#define G_BOWC 512
static const char *const BODY_NAME[NBODY] = {"GONG", "CYMBAL", "BOWL", "WATER", "WIRE"};
static const char *const EXC_NAME[3] = {"RUB", "BOW", "SCRAPE"};
static const uint32_t G_R[NBODY][GM] = {        /* Q16: where the modes lie over the note */
    {65536, 98960, 131072, 171049, 199229, 266732, 340787, 419430},   /* 1, 1.51, 2, 2.61, 3.04, 4.07, 5.2, 6.4: wide apart (close together and low, it only booms) */
    {65536, 113377, 152699, 256246, 269353, 412877, 439747, 481034},
    {65536, 65765, 177603, 178389, 337510, 338690, 530842, 532152},
    {65536, 77988, 96338, 116654, 151388, 185467, 237240, 410911},
    {65536, 131858, 199754, 269877, 343015, 419758, 501023, 587334}};
static const uint32_t G_OCT[NBODY] = {65536, 262144, 131072, 262144, 32768};   /* Q16: how far over the key the body sits */
static const uint32_t G_T[NBODY] = {14000, 5000, 22000, 4500, 7000};             /* ms: how long the lowest mode rings (DAMP at 10) */
static const uint16_t G_HK[NBODY] = {30, 64, 90, 50, 40};                     /* Q8: each mode up rings so much shorter */
static const uint16_t G_WB[NBODY] = {250, 0, 0, 1300, 0};                      /* Q15: the water: 4 % either way (the gong: a shimmer) */
static const uint16_t G_FT[256] = {             /* friction against sliding speed: (x + 0.75)^-4, 1 at most; x = index / 32 */
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 28972, 25711, 22896, 20456, 18333, 16478, 14852,
    13421, 12159, 11042, 10050, 9167, 8379, 7674, 7041, 6472, 5960, 5497, 5079, 4699, 4354, 4041, 3755,
    3494, 3255, 3036, 2835, 2651, 2482, 2325, 2181, 2048, 1925, 1811, 1705, 1607, 1516, 1431, 1352,
    1279, 1210, 1146, 1086, 1030, 977, 928, 882, 839, 798, 760, 724, 690, 658, 628, 600,
    573, 548, 524, 501, 480, 459, 440, 422, 405, 388, 373, 358, 344, 330, 317, 305,
    294, 283, 272, 262, 253, 243, 235, 226, 218, 211, 203, 196, 190, 183, 177, 171,
    166, 160, 155, 150, 145, 141, 136, 132, 128, 124, 120, 117, 113, 110, 107, 103,
    100, 98, 95, 92, 89, 87, 85, 82, 80, 78, 76, 74, 72, 70, 68, 66,
    64, 63, 61, 60, 58, 57, 55, 54, 52, 51, 50, 49, 47, 46, 45, 44,
    43, 42, 41, 40, 39, 38, 37, 37, 36, 35, 34, 33, 33, 32, 31, 31,
    30, 29, 29, 28, 28, 27, 26, 26, 25, 25, 24, 24, 23, 23, 22, 22,
    21, 21, 21, 20, 20, 19, 19, 19, 18, 18, 18, 17, 17, 17, 16, 16,
    16, 15, 15, 15, 15, 14, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12,
    12, 12, 11, 11, 11, 11, 11, 11, 10, 10, 10, 10, 10, 10, 9, 9,
    9, 9, 9, 9, 9, 8, 8, 8, 8, 8, 8, 8, 8, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6};
static volatile uint32_t p_gbody, p_gexc, p_gpress = 8, p_gdamp = 10, p_gscale = 8;
static struct { int32_t y1[GM], y2[GM], dq, pe, pg, raj, gren, fdc, vs, rw, rt; uint32_t rph; } gv[NV];
static int32_t g_ex, g_pr = 16384, g_dc[2];
static inline int32_t dm_clip(int32_t t);
static uint32_t g_isqrt(uint32_t x) { uint32_t r = 0, b = 1u << 30; while (b > x) b >>= 2; while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return r; }
static void engine_g(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k, bi, sc, tm, fc16, fc2, grate;
    int32_t w[3] = {0, 0, 0}, hk, wb, slope, tgt;
    g_ex += ((int32_t)(p_gexc * 1024u) - g_ex) / 4;
    g_pr += ((int32_t)(p_gpress * 2048u) - g_pr) / 4;
    bi = p_gbody % NBODY;
    k = (uint32_t)g_ex >> 13;
    if (k >= 2u) w[2] = 8192; else { w[k] = 8192 - (g_ex & 8191); w[k + 1u] = g_ex & 8191; }
    hk = G_HK[bi]; wb = G_WB[bi];
    tm = (uint32_t)(((uint64_t)G_T[bi] * pitch_q16(((int32_t)p_gdamp - 10) * 24576)) >> 16);   /* DAMP: a step is half an octave of time */
    tm = tm < 15u ? 15u : tm > 200000u ? 200000u : tm;
    sc = (uint32_t)(((uint64_t)G_OCT[bi] * pitch_q16(((int32_t)p_gscale - 8) * 12288)) >> 16);   /* SCALE: 3 semitones a step */
    fc16 = (446u * pitch_q16((g_pr * 15) >> 1)) >> 16;   /* what is woken: up to 300 Hz .. 9.6 kHz (65536 = the sample rate) */
    fc2 = fc16 * fc16;
    slope = 640 - ((g_pr * 512) >> 15);         /* Q8: the bow's curve, 2.5 (light) .. 0.5 (hard) */
    tgt = ((32768 - g_pr) * 7) >> 3;            /* the mode a bow favours: light, the top one: Q12 a mode */
    grate = 2u + ((uint32_t)g_pr >> 10);
    for (v = 0; v < NV; v++) {
        int32_t g = voice[v].gate << 8, a1[GM], a2[GM], gs[GM], gr[GM], gb[GM], y1[GM], y2[GM];
        int32_t pe = gv[v].pe, dq = gv[v].dq, vb, vb8, bow, raj = gv[v].raj, gren = gv[v].gren, fdc = gv[v].fdc, vs = gv[v].vs;
        uint32_t base, rinc, rph = gv[v].rph, K;
        if (voice[v].eng != 6u) continue;
        if (!g && !dq) {
            if (gv[v].pg >= 0) { for (k = 0; k < GM; k++) gv[v].y1[k] = gv[v].y2[k] = 0; gv[v].pe = gv[v].vs = gv[v].fdc = 0; gv[v].pg = -1; voice[v].amp = 0; }
            continue;
        }
        base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16);
        for (k = 0; k < NOSC; k++) {            /* DRIFT, the water, the hand that rubs: as the swarm's oscillators wander */
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
        }
        gv[v].pg = g;
        bow = w[1] && g ? (int32_t)(((int64_t)G_BOWC * w[1] >> 13) * (pe >> 8) / 11430) : 0;
        vb = (g >> 8) * 23; if (vb < 2048) vb = 2048;   /* the bow's speed: a mode at full, at velocity 127 (in sums: >> 2) */
        vb8 = vb * 7;
        K = (uint32_t)((slope << 21) / vb);
        if (!(rnd() & 63u)) gv[v].rt = (int32_t)(rnd() >> 16) - 32768;   /* the hand: somewhere else every third of a second or so */
        gv[v].rw += (gv[v].rt - gv[v].rw) >> 5;
        rinc = (uint32_t)(((uint64_t)(uint32_t)((((uint64_t)base * sc) >> 16) >> 1) * pitch_q16(((gv[v].rw * (16384 + drift * 2048)) >> 15) + (voice[v].wp[1] >> 4) - (((g_pr - 16384) * 24576) >> 15))) >> 16);   /* an octave under the body, 4 .. 12 semitones either way; pressed hard, lower */
        for (k = 0; k < GM; k++) {
            uint32_t r = G_R[bi][k];
            uint64_t t = ((((uint64_t)base * sc) >> 16) * r) >> 16;
            int32_t bq = ((voice[v].wp[k & 3u] * wb) >> 15) + ((voice[v].wp[(k + 1u) & 3u] * drift) >> 11);
            uint32_t d, u, f16, hw, sq;
            int32_t rq, x2, c, tw;
            const int32_t Q = 1 << 28;
            y1[k] = gv[v].y1[k]; y2[k] = gv[v].y2[k];
            t += (uint64_t)(((int64_t)t * bq) >> 15);
            if (t > 0x45000000u || t < 2000u) { a1[k] = a2[k] = gs[k] = gr[k] = gb[k] = 0; continue; }   /* (over 11.9 kHz: left out) */
            d = (uint32_t)(((uint64_t)(672900000u / tm) * (256u + (uint32_t)hk * k)) >> 8);   /* 1 - r, Q32: 6.91 / (the time in frames) */
            d = d > 0x08000000u ? 0x08000000u : d < 2000u ? 2000u : d;
            rq = 0x40000000 - (int32_t)(d >> 2);
            u = (uint32_t)(((uint64_t)(uint32_t)t * 1686629713u) >> 32);   /* the angle a frame, Q28 */
            x2 = (int32_t)(((int64_t)u * u) >> 28);
            c = Q - x2 / 56;                    /* its cosine, to a part in 10^8 (a table's sine would put the low modes out of tune) */
            c = Q - (int32_t)(((int64_t)x2 * c) >> 28) / 30;
            c = Q - (int32_t)(((int64_t)x2 * c) >> 28) / 12;
            c = Q - (int32_t)(((int64_t)x2 * c) >> 28) / 2;
            a1[k] = (int32_t)(((int64_t)rq * c) >> 28);    /* 2 r cos, Q29 */
            a2[k] = (int32_t)(((int64_t)rq * rq) >> 31);   /* r^2, Q29 */
            f16 = (uint32_t)t >> 16;
            hw = ((fc2 >> 12) * 32768u) / ((fc2 + f16 * f16) >> 12);
            gs[k] = (sine((uint32_t)t) * (int32_t)hw) >> 15;   /* what goes in once rings at as much (less what PRESS leaves out) */
            sq = g_isqrt(d);                    /* Q16 */
            gr[k] = (int32_t)(((uint32_t)gs[k] * sq) >> G_RUB);   /* what keeps coming: as loud however long the body rings */
            tw = (int32_t)k * 4096 - tgt; tw = tw < 0 ? -tw : tw; tw = 32768 - tw; if (tw < 8192) tw = 8192;
            {                                   /* the bow: as strong on every mode however long it rings (but the long ones start no slower than 1.5 s ones) */
                uint64_t gbq = ((uint64_t)(d < 450000u ? 450000u : d) * (uint32_t)((bow * tw) >> 15)) >> 0;
                gb[k] = gbq > 0x7fffffffu ? 0x7fffffff : (int32_t)gbq;
            }
        }
        for (i = 0; i < n; i++) {
            int32_t ec = 0, f = 0, l = 0, r = 0, s, pq;
            if (g) { pe += att; if (pe > g) pe = g; } else { pe -= rel * 4 + 64; if (pe < 0) pe = 0; }
            if (g) { dq += 65536; if (dq > G_FULL) dq = G_FULL; } else { dq -= rel; if (dq < 0) dq = 0; }
            pq = pe >> 8;
            if (w[0]) {                         /* the rub: a saw (stick, stick, slip), each tooth its own height */
                rph += rinc;
                if (rph < rinc) raj = 27000 + (int32_t)(rnd() >> 20);   /* (a little: much of it is plain noise) */
                s = (((int32_t)(rph >> 16) - 32768) * raj) >> 15;
                ec += (s * w[0]) >> 13;
            }
            if (w[2]) {                         /* the scrape: grains of noise */
                if ((rnd() & 1023u) < grate) gren = 32767;
                gren -= (gren >> 7) + 1; if (gren < 0) gren = 0;
                s = (((int32_t)(rnd() >> 16) - 32768) * gren) >> 15;
                ec += (s * w[2] * 5) >> 12;
            }
            ec = (ec * pq) >> 17;
            if (bow) {
                int32_t dv = vb - vs, ad = dv < 0 ? -dv : dv, ix = ad >= vb8 ? 255 : (int32_t)(((uint32_t)(ad >> 8) * K) >> 16);
                f = (int32_t)(((int64_t)dv * G_FT[ix > 255 ? 255 : ix]) >> 15);
                f += (((int32_t)(rnd() >> 16) - 32768) * (vb >> 12)) >> 6;   /* (rosin: what it starts from) */
                fdc += (f - fdc) >> 11; f -= fdc;
            }
            vs = 0;
            for (k = 0; k < GM; k++) {
                int32_t y, in = (ec * gr[k]) >> 15;
                if (bow) in += (int32_t)(((int64_t)f * gb[k]) >> 32);
                y = (int32_t)(((int64_t)a1[k] * y1[k] - (int64_t)a2[k] * y2[k]) >> 29) + in;
                y = y > (1 << 28) ? (1 << 28) : y < -(1 << 28) ? -(1 << 28) : y;
                y2[k] = y1[k]; y1[k] = y;
                vs += y >> 2;
                if (k & 1u) r += y >> 7; else l += y >> 7;
            }
            s = l; l = (3 * l + r) >> 2; r = (3 * r + s) >> 2;   /* the modes by turns left and right, a quarter into the other */
            l = dm_clip(l); r = dm_clip(r);     /* a mode at full is 32768: bent from there, flat at 1.5 (where a rub finds a resonance, it howls) */
            l = (((l * (dq >> 8)) >> 14) * G_GAIN) >> 4;
            r = (((r * (dq >> 8)) >> 14) * G_GAIN) >> 4;
            out[2u * i] += (l * vol) >> 15;
            out[2u * i + 1u] += (r * vol) >> 15;
        }
        for (k = 0; k < GM; k++) { gv[v].y1[k] = y1[k]; gv[v].y2[k] = y2[k]; }
        gv[v].pe = pe; gv[v].dq = dq; gv[v].raj = raj; gv[v].gren = gren; gv[v].fdc = fdc; gv[v].vs = vs; gv[v].rph = rph;
        voice[v].amp = g ? (pe > 256 ? pe : 256) : dq;
    }
    (void)g_dc;
}

/* ---- engine H, FLUCTUS. Every note is three layers on the same pitch:
 * CHOIR: three saws, one in the middle and one a side, detuned, through a low-pass that follows the note;
 * PARTIALS: eight harmonics, each wandering by itself in level and a little in tune;
 * BREATH: noise through three resonators on the note, its octave and its twelfth, from air to glass.
 * Nothing in it stands still: MOTION is how far everything wanders (pitches, the filter, the harmonics' levels,
 * where the note sits), each on a walk of its own (Ornstein-Uhlenbeck, 6 s or so). TIMBRE (MORE) is the brightness
 * of all three; on the ENV page DETUNE (the saws apart, to 40 cents), STRETCH (the harmonics pulled apart: bells),
 * GLASS (the resonators' Q, 2 .. 600) and TIDE (the brightness rising and falling by itself, once a minute).
 * A resonator fed with noise is made as in RESON: the noise smoothed (two of them, a quarter turn apart) times a
 * sine and a cosine at the note; that is the same thing, and holds at any Q in whole numbers */
#define HNP 8u
#define H_GAIN 250                              /* Q8: as loud as the other engines */
static volatile uint32_t p_hch = 10, p_hpa = 10, p_hbr = 6, p_hmo = 8, p_htim = 8, p_hdet = 8, p_hstr, p_hgla = 8, p_htide = 6;
static struct {
    uint32_t cph[3], pph[HNP], rph[3];
    int32_t lp[4];                              /* CHOIR's low-pass: left two stages, right two (<< 8) */
    int32_t ri[3], rq[3];                       /* BREATH: each resonator's two smoothed noises */
    int32_t pac[HNP];                           /* PARTIALS: each one's level now, Q15 */
    int32_t ou[24];                             /* the walks, Q15 (about +-0.6): 0..2 the saws' pitch, 3 the filter, 4..11 the
                                                 * harmonics' levels, 12..19 their pitch, 20..22 the resonators', 23 the place */
} hv[NV];
static int32_t hg[3];                           /* CHOIR, PARTIALS, BREATH as they are now (they glide) */
static uint32_t h_tide;
static const int32_t H_L2K[HNP] = {0, 4096, 6492, 8192, 9511, 10588, 11499, 12288};   /* log2 of 1..8, Q12 */
static const int32_t H_PAN[NV] = {0, -9830, 9830, -4915};   /* (one note alone: in the middle) */
static uint32_t g_isqrt(uint32_t x);

static void engine_h(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k;
    int32_t m = (int32_t)p_hmo * 2048, mw, bright, sb;
    hg[0] += ((int32_t)(p_hch * 2048u) - hg[0]) / 4;
    hg[1] += ((int32_t)(p_hpa * 2048u) - hg[1]) / 4;
    hg[2] += ((int32_t)(p_hbr * 2048u) - hg[2]) / 4;
    mw = (m * ((32768 + 2 * m) >> 2)) >> 13;    /* MOTION's reach: 0 .. 3, three times as wide at the top (the product whole was
                                                 * past 2^31 from MOTION 13 on: the reach turned negative there, and fell from 13 to 16) */
    h_tide += 415500u;                          /* one turn a minute */
    bright = ((int32_t)p_htim - 8) * 2048 + ((sine(h_tide) * (int32_t)p_htide) >> 5);   /* -0.5 .. 0.5, the tide on it */
    sb = 18022 + (bright * 4) / 5;
    sb = sb < 1638 ? 1638 : sb > 32768 ? 32768 : sb;
    for (v = 0; v < NV; v++) {
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16);
        uint32_t cph[3], cst[3], cin[3], pph[HNP], pst[HNP], rph[3], rst[3], ra[3], ca;
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, lp[4], ri[3], rq[3], rg[3], pac[HNP], pda[HNP], *ou = hv[v].ou, gl, gr, t;
        const int32_t on_c = hg[0] > 0 || p_hch, on_p = hg[1] > 0 || p_hpa, on_b = hg[2] > 0 || p_hbr;
        if (voice[v].eng != 7u) continue;
        if (!amp && !g) { for (k = 0; k < 4u; k++) hv[v].lp[k] = 0; for (k = 0; k < 3u; k++) hv[v].ri[k] = hv[v].rq[k] = 0; continue; }
        for (k = 0; k < NOSC; k++) {            /* DRIFT: as the swarm's oscillators wander (the whole note) */
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
        }
        base = (uint32_t)((int64_t)base + (((int64_t)base * (voice[v].wp[0] * drift)) >> 26));
        for (k = 0; k < 24u; k++) {             /* the walks: back toward 0 by 1/1024 a block, a kick of unit variance */
            uint32_t r = rnd();
            int32_t x = ou[k], s = (int32_t)((r & 1023u) + ((r >> 10) & 1023u) + ((r >> 20) & 1023u)) - 1536;
            x += ((s * 869) >> 9) - ((x + 512) >> 10);
            ou[k] = x > 49152 ? 49152 : x < -49152 ? -49152 : x;
        }
        /* CHOIR: the saws' steps (the side ones apart by DETUNE, each wandering to 21 cents), the low-pass: over the
         * note by 1 .. 40 harmonics (TIMBRE, the tide and its own walk move it) */
        {
            int32_t dc = (int32_t)(p_hdet * p_hdet * 32u) / 5, ce, hc;
            uint32_t fc, w;
            for (k = 0; k < 3u; k++) {
                cst[k] = (uint32_t)(((uint64_t)base * pitch_q16((k == 1u ? -dc : k == 2u ? dc : 0) + (((((mw >> 2) * ou[k]) >> 13) * 287) >> 15))) >> 16);
                cin[k] = 0x80000000u / ((cst[k] >> 12) | 1u);
                cph[k] = hv[v].cph[k];
            }
            ce = 14746 + (bright * 3) / 5 + (((((mw >> 2) * ou[3]) >> 13) * 6554) >> 15);
            ce = ce < 0 ? 0 : ce > 32768 ? 32768 : ce;
            hc = 256 + ((9984 * ((ce * ce) >> 15)) >> 15);                 /* Q8: 1 .. 40 */
            { uint64_t f = ((uint64_t)base * (uint32_t)hc) >> 8; fc = f > 1558000000u ? 1558000000u : f < 1950000u ? 1950000u : (uint32_t)f; }   /* 20 Hz .. 16 kHz */
            w = (uint32_t)(((uint64_t)fc * 411775u) >> 32);                /* 2 pi f / fs, Q16 */
            ca = 65536u - 0xFFFFFFFFu / (65536u + w);                      /* w / (1 + w) */
            for (k = 0; k < 4u; k++) lp[k] = hv[v].lp[k];
        }
        /* PARTIALS: where each one is (STRETCH pulls them apart, each wanders to 15 cents) and how loud: each octave up
         * 0.3 .. 3 times quieter in octaves (TIMBRE), its own walk on top (MOTION: to 2.4 octaves up or down);
         * together always as loud */
        {
            int32_t pe = 16384 - (bright * 7) / 10, pw, sx = 4096 + (int32_t)p_hstr * 31, a[HNP];
            uint32_t sum = 0, rms;
            pe = pe < 0 ? 0 : pe > 32768 ? 32768 : pe;
            pw = 1229 + ((11059 * pe) >> 15);
            for (k = 0; k < HNP; k++) {
                uint64_t f = ((uint64_t)base * pitch_q16(((sx * H_L2K[k]) >> 12) * 12 + (((((mw >> 2) * ou[12u + k]) >> 13) * 205) >> 15))) >> 16;
                int32_t ex = -((pw * H_L2K[k]) >> 12) + ((((m * ou[4u + k]) >> 15) * 6554) >> 15);
                ex = ex < -40960 ? -40960 : ex > 12288 ? 12288 : ex;
                a[k] = f > 1460000000u ? 0 : (int32_t)(pitch_q16(ex * 12) >> 6);   /* (over 15 kHz: left out) */
                pst[k] = (uint32_t)f;
                sum += (uint32_t)(a[k] * a[k]);
            }
            rms = g_isqrt(sum) | 1u;
            for (k = 0; k < HNP; k++) {
                pac[k] = hv[v].pac[k]; pph[k] = hv[v].pph[k];
                pda[k] = ((int32_t)((uint32_t)a[k] * 19661u / rms) - pac[k]) / (int32_t)n;
            }
        }
        /* BREATH: the resonators at 1, 2 and 3 times the note (each wandering to 36 cents), as wide as GLASS says, as
         * loud whatever the width and the pitch; the upper two quieter as it darkens */
        {
            uint32_t iq = pitch_q16(-(int32_t)p_hgla * 25280) >> 1;       /* 1 / Q, Q16: 1/2 .. 1/600 */
            for (k = 0; k < 3u; k++) {
                uint64_t f = (((uint64_t)base * (k + 1u)) * pitch_q16(((((mw >> 2) * ou[20u + k]) >> 13) * 492) >> 15)) >> 16;
                uint32_t a;
                if (f > 1558000000u) f = 1558000000u;
                a = (uint32_t)(((((uint64_t)f * 205887u) >> 16) * iq) >> 16);   /* pi f / (Q fs), of 2^32 */
                a = a < 256u ? 256u : a > 0x40000000u ? 0x40000000u : a;
                rst[k] = (uint32_t)f; ra[k] = a;
                rg[k] = (int32_t)((g_isqrt(0xFFFFFFFFu / (a >> 8)) * 181u) >> 3);   /* sqrt(2 / a), Q8 */
                if (k) rg[k] = (int32_t)(((int64_t)rg[k] * (k == 2u ? (sb * sb) >> 15 : sb)) >> 15);
                rph[k] = hv[v].rph[k]; ri[k] = hv[v].ri[k]; rq[k] = hv[v].rq[k];
            }
        }
        t = H_PAN[v] + (((((mw >> 2) * ou[23]) >> 13) * 13107) >> 15);            /* its place: it wanders too */
        t = t < -32768 ? -32768 : t > 32768 ? 32768 : t;
        gl = t > 0 ? 32768 - t : 32768; gr = t < 0 ? 32768 + t : 32768;
        for (i = 0; i < n; i++) {
            int32_t l = 0, r = 0, c = 0, s;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            if (on_c) {                         /* three saws, their steps rounded (no aliasing: a parabola each side of the jump) */
                int32_t sw[3];
                for (k = 0; k < 3u; k++) {
                    uint32_t ph = cph[k] += cst[k], nn = 0u - ph;
                    s = (int32_t)(ph >> 16) - 32768;
                    if (ph < cst[k]) { int32_t q = 32768 - (int32_t)(((ph >> 12) * cin[k]) >> 16); if (q > 0) s += (q * q) >> 15; }
                    else if (nn < cst[k]) { int32_t q = 32768 - (int32_t)(((nn >> 12) * cin[k]) >> 16); if (q > 0) s -= (q * q) >> 15; }
                    sw[k] = s;
                }
                lp[0] += (int32_t)(((int64_t)((((sw[0] >> 1) + sw[1]) << 8) - lp[0]) * ca) >> 16);
                lp[1] += (int32_t)(((int64_t)(lp[0] - lp[1]) * ca) >> 16);
                lp[2] += (int32_t)(((int64_t)((((sw[0] >> 1) + sw[2]) << 8) - lp[2]) * ca) >> 16);
                lp[3] += (int32_t)(((int64_t)(lp[2] - lp[3]) * ca) >> 16);
                l += ((lp[1] >> 9) * hg[0]) >> 15; r += ((lp[3] >> 9) * hg[0]) >> 15;
            }
            if (on_p) {                         /* the first two in the middle (they are most of it); 3, 5, 7 to one side, 4, 6, 8 to the other */
                int32_t a = 0, b = 0;
                for (k = 0; k < HNP; k++) {
                    pph[k] += pst[k]; pac[k] += pda[k];
                    s = (sine(pph[k]) * pac[k]) >> 15;
                    if (k < 2u) c += s; else if (k & 1u) a += s; else b += s;
                }
                c = (c * hg[1]) >> 15; l += (a * hg[1]) >> 15; r += (b * hg[1]) >> 15;
            }
            if (on_b) {
                int32_t y[3];
                for (k = 0; k < 3u; k++) {
                    uint32_t z = rnd();
                    int32_t q;
                    ri[k] += (int32_t)(((int64_t)((int32_t)(int16_t)z * 16384 - ri[k]) * ra[k]) >> 32);
                    rq[k] += (int32_t)(((int64_t)((int32_t)(int16_t)(z >> 16) * 16384 - rq[k]) * ra[k]) >> 32);
                    rph[k] += rst[k];
                    q = (int32_t)(((int64_t)ri[k] * sine(rph[k] + 0x40000000u) + (int64_t)rq[k] * sine(rph[k])) >> 15);
                    y[k] = (int32_t)(((int64_t)q * rg[k]) >> 23);
                }
                c += (y[0] * hg[2]) >> 15; l += (y[1] * hg[2]) >> 15; r += (y[2] * hg[2]) >> 15;
            }
            l = (((l + c) >> 1) * gl) >> 14; r = (((r + c) >> 1) * gr) >> 14;
            l = (l * H_GAIN) >> 8; r = (r * H_GAIN) >> 8;
            l = l > 60000 ? 60000 : l < -60000 ? -60000 : l; r = r > 60000 ? 60000 : r < -60000 ? -60000 : r;   /* (room for the level below) */
            out[2u * i] += (((l * (amp >> 8)) >> 15) * vol) >> 15;
            out[2u * i + 1u] += (((r * (amp >> 8)) >> 15) * vol) >> 15;
        }
        for (k = 0; k < 3u; k++) { hv[v].cph[k] = cph[k]; hv[v].rph[k] = rph[k]; hv[v].ri[k] = ri[k]; hv[v].rq[k] = rq[k]; }
        for (k = 0; k < 4u; k++) hv[v].lp[k] = lp[k];
        for (k = 0; k < HNP; k++) { hv[v].pph[k] = pph[k]; hv[v].pac[k] = pac[k]; }
        voice[v].amp = amp;
    }
}

/* ---- engine I, GRANUM: grains of what the other engines play (a live granulator). The last second and a half of the other engines, as they sound before
 * ABYSS, DOOM and the space, is kept (one side, half the rate: 64 KB of the pool). A key plays grains cut from it:
 * short pieces under a soft window, many at once, at the key's pitch (C3: as it was played).
 * GRAIN: a piece's length, 10 ms .. 1 s. DENSITY: 1.5 .. 96 a second. SPRAY: how far from the place and the beat
 * each one falls. SCALE: more and more of them an octave, a fifth, a Hijaz degree away.
 * SOURCE (MORE): ENGINES, or TONE (a tone of its own on C3: it plays with nothing else sounding; so it wakes).
 * On the ENV page: SCAN: how fast the place moves through what is kept (8: as fast as it was played); REVERSE: how
 * many play backwards; SHAPE: the window, from even to struck; LOCK: nothing new is kept.
 * It keeps only while another engine sounds: let that go and the grains go on from what was last there */
#define GRN 32768u                              /* what is kept: 1.49 s at 22.05 kHz */
#define GNG 6u                                  /* grains a note at once */
#define I_GAIN 500                              /* Q8 */
static const uint16_t I_LEN[NAMT] = {441, 588, 784, 1046, 1395, 1860, 2480, 3307, 4410, 5881, 7842, 10458, 13946, 18597, 24800, 33071, 44100};   /* frames */
static const uint16_t I_IVL[NAMT] = {29400, 22671, 17482, 13481, 10395, 8016, 6181, 4767, 3676, 2834, 2186, 1685, 1300, 1002, 773, 596, 459};   /* frames between two */
static const uint32_t I_SCA[9] = {131072, 32768, 98304, 196608, 49152, 69905, 81920, 87381, 104858};   /* an octave up, down, a fifth up, a twelfth, a fourth down, Hijaz's b2, 3, 4, b6 */
static volatile uint32_t p_igr = 10, p_iden = 10, p_ispr = 6, p_isca, p_isrc, p_iscan = 8, p_irev, p_ishp, p_ilock;
static int16_t gr_buf[GRN] FX_POOL;
static uint32_t gr_w, gr_scan, gr_fill, gr_src = 1u;   /* where it writes, where the grains start, how far the tone is laid (GRN: done) */
static struct { uint32_t pos, wph, wa, wb; int32_t step; int16_t gl, gr; uint8_t on; } gg[NV][GNG];
static int32_t gr_next[NV];
static uint8_t gr_ready;                        /* something is kept (2 s after power-on) */

static void engine_i(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t att, int32_t rel, int32_t drift)
{
    uint32_t v, i, k, w0;
    /* what is kept. TONE (and at power-on, till something is played): six harmonics on C3, twice, a hair apart, laid in a
     * hundred a block. ENGINES: every other frame of what has been added up so far, both sides together, halved */
    if (gr_src != p_isrc) { gr_src = p_isrc; if (gr_src) gr_fill = 0; }
    if (gr_fill < GRN) {
        static const int32_t INV[6] = {32768, 16384, 10923, 8192, 6554, 5461};
        for (i = 0; i < 96u && gr_fill < GRN; i++, gr_fill++) {   /* (2 s for all of it: more a block and the block came late) */
            uint32_t a = gr_fill * 25480120u, b = gr_fill * 25556560u;
            int32_t s = 0;
            for (k = 1; k <= 6u; k++) s += ((sine(a * k) + sine(b * k)) * INV[k - 1u]) >> 15;
            gr_buf[gr_w] = (int16_t)(s >> 3); gr_w = (gr_w + 1u) & (GRN - 1u);
        }
    } else if (!gr_src && !p_ilock && (eng_on & 255u)) {
        for (i = 0; i + 1u < n; i += 2u) {
            int32_t s = (out[2u * i] + out[2u * i + 1u] + out[2u * i + 2u] + out[2u * i + 3u]) >> 3;
            gr_buf[gr_w] = (int16_t)(s > 32767 ? 32767 : s < -32767 ? -32767 : s); gr_w = (gr_w + 1u) & (GRN - 1u);
        }
    }
    if (gr_fill >= GRN) gr_ready = 1;
    w0 = gr_w;
    gr_scan += n * (p_iscan * 8192u);           /* (a frame at the pitch as played is 65536: a 32768th of what is kept, of 2^32) */
    if (!(eng_on & 256u)) return;
    for (v = 0; v < NV; v++) {
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16), len = I_LEN[p_igr % NAMT], ivl = I_IVL[p_iden % NAMT], la, ratio;
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, gn, sx, nx = gr_next[v];
        if (voice[v].eng != 8u) continue;
        if (!amp && !g) { for (k = 0; k < GNG; k++) gg[v][k].on = 0; gr_next[v] = 0; continue; }
        for (k = 0; k < NOSC; k++) {            /* DRIFT: as the swarm's oscillators wander (the whole note) */
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
        }
        base = (uint32_t)((int64_t)base + (((int64_t)base * (voice[v].wp[0] * drift)) >> 26));
        ratio = (uint32_t)(((uint64_t)base * 22093943u) >> 32);   /* the key over C3, Q16 */
        if (ratio > 524288u) ratio = 524288u;
        la = (len * (16u - (p_ishp > 14u ? 14u : p_ishp))) >> 5;   /* SHAPE: the way in, from half of it to a sixteenth */
        if (la < 32u) la = 32u;
        gn = (int32_t)(len * 256u / ivl);       /* how many sound at once, Q8: together as loud whatever GRAIN and DENSITY */
        sx = gn < 16 ? 16 : gn;                 /* fewer than one at a time: more of them into the space, so it fills as a held */
        sx = sx < 256 ? (int32_t)(4096u / g_isqrt((uint32_t)sx)) - 256 : 0;   /* note fills it (to 4 times; Q8, over the 1 that goes anyway) */
        gn = gn < 256 ? 256 : gn > (int32_t)(GNG * 256u) ? (int32_t)(GNG * 256u) : gn;
        gn = (int32_t)(I_GAIN * 16u / g_isqrt((uint32_t)gn));
        for (i = 0; i < n; i++) {
            int32_t l = 0, r = 0;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            if (--nx <= 0) {                    /* the next grain: where, how high, which way, where it sits */
                uint32_t z = rnd(), y = rnd();
                nx = (int32_t)ivl + (((int32_t)ivl * ((int32_t)(z & 0xFFFFu) - 32768) >> 15) * (int32_t)p_ispr >> 4);
                if (nx < 16) nx = 16;
                for (k = 0; k < GNG && gg[v][k].on; k++) ;
                if (k < GNG && g && gr_ready) {
                    uint32_t st = ratio;
                    if (p_isca && ((y >> 8) & 15u) < p_isca) st = (uint32_t)(((uint64_t)st * I_SCA[((y >> 12) & 0xFFFFu) * (1u + p_isca / 2u) >> 16]) >> 16);
                    if (st > 1048576u) st >>= 1;
                    gg[v][k].pos = gr_scan - (uint32_t)(((uint64_t)(z >> 1) * p_ispr) >> 4);
                    gg[v][k].step = ((y & 15u) < p_irev) ? -(int32_t)st : (int32_t)st;
                    if (gg[v][k].step < 0) gg[v][k].pos += (uint32_t)(((uint64_t)st * len) );   /* (backwards: from its far end) */
                    gg[v][k].wph = 0; gg[v][k].wa = 0x80000000u / la; gg[v][k].wb = 0x80000000u / (len - la);
                    gg[v][k].gl = (int16_t)(16384 + ((y >> 17) & 16383u)); gg[v][k].gr = (int16_t)(49150 - gg[v][k].gl);   /* (somewhere between: 0.5 .. 1 a side) */
                    gg[v][k].on = 1;
                }
            }
            for (k = 0; k < GNG; k++) if (gg[v][k].on) {
                uint32_t ix = gg[v][k].pos >> 17, d = (ix - w0) & (GRN - 1u), ph = gg[v][k].wph;
                int32_t a = gr_buf[ix], s, w;
                s = a + (((gr_buf[(ix + 1u) & (GRN - 1u)] - a) * (int32_t)((gg[v][k].pos >> 2) & 32767u)) >> 15);
                w = (32767 - sine(ph + 0x40000000u)) >> 1;
                if (d < 256u) w = (w * (int32_t)d) >> 8;                    /* (where it is being written is a seam: a grain passing it dips, it does not click) */
                else if (d > GRN - 257u) w = (w * (int32_t)(GRN - d)) >> 8;
                s = (s * w) >> 15;
                l += (s * gg[v][k].gl) >> 15; r += (s * gg[v][k].gr) >> 15;
                gg[v][k].pos += (uint32_t)gg[v][k].step;
                gg[v][k].wph = ph + (ph < 0x80000000u ? gg[v][k].wa : gg[v][k].wb);
                if (gg[v][k].wph < ph) gg[v][k].on = 0;
            }
            l = (l * gn) >> 8; r = (r * gn) >> 8;
            l = l > 60000 ? 60000 : l < -60000 ? -60000 : l; r = r > 60000 ? 60000 : r < -60000 ? -60000 : r;
            l = (((l * (amp >> 8)) >> 15) * vol) >> 15; r = (((r * (amp >> 8)) >> 15) * vol) >> 15;
            out[2u * i] += l; out[2u * i + 1u] += r;
            if (sx && i < FX_AUXN) { fx_aux[2u * i] += (l * sx) >> 8; fx_aux[2u * i + 1u] += (r * sx) >> 8; }
        }
        gr_next[v] = nx; voice[v].amp = amp;
    }
}

/* ---- ABYSS: under every engine, what makes a low drone dark and not just low (a deep sine is nearly all under
 * 160 Hz, where the ear hears little)
 * the grit: what is played, cut off at a third of its own level (so it works at any level), and of that only what
 *   lies under 500 Hz: the low notes get the harmonics between 100 and 500 Hz, close notes grind on each other
 * the rumble: noise between 30 and 120 Hz, left and right apart, as loud as what is played: no pitch, a place
 * RESON: its modes are no harmonics of each other (HIJAZ: semitones apart), so cutting them off also makes the
 *   differences between them: a growl far under the note, the more the more of them ring at once (a long RING).
 *   There the grit keeps only what lies over the lowest mode sounding (18 dB an octave) */
static volatile uint32_t p_abyss;
static uint32_t ab_cur;
static int32_t ab_hp, ab_h1[2], ab_h2[2], ab_h3[2];
static int32_t ab_pi, ab_po, ab_gn = 4096;        /* the peaks going in and coming out (kept 3 s), and the gain that makes them alike, Q12 */
static int32_t ab_env, ab_renv, ab_g1[2], ab_g2[2], ab_n1[2], ab_n2[2], ab_n3[2], ab_n4[2], ab_n5[2];
#define AB_GRIT 9                               /* (levels: set by measurement) */
#define AB_RUMBLE 10
static void abyss(int32_t *out, uint32_t n)
{
    uint32_t i, c;
    int32_t d = (int32_t)(p_abyss * 2048u) - (int32_t)ab_cur, aa, gs, gd;
    ab_cur += (uint32_t)(d > 7 || d < -7 ? d / 8 : d);
    aa = (int32_t)ab_cur;
    {
        int32_t t = ab_low ? (int32_t)(ab_low / 20861u) : 0;   /* the step of a one-pole at that pitch, Q15 (2 pi f / fs) */
        if (t > 6000) t = 6000;
        if (ab_low) ab_hp = ab_hp ? ab_hp + ((t - ab_hp) >> 2) : t;
        else if (!(eng_on & 4u)) { ab_hp = 0; for (c = 0; c < 2u; c++) ab_h1[c] = ab_h2[c] = ab_h3[c] = 0; }   /* (RESON and no note: as it was, for what still rings) */
    }
    if (!aa) {                                  /* off: the gain it had goes back to 1 smoothly (the peaks it kept are old: no jump) */
        ab_pi = ab_po = 0;
        if (ab_gn >= 4090) { ab_gn = 4096; return; }
        gs = ab_gn << 8; ab_gn += ((4096 - ab_gn) >> 3) + 1; gd = ((ab_gn << 8) - gs) / (int32_t)n;
        for (i = 0; i < 2u * n; i++) { if (!(i & 1u)) gs += gd; out[i] = (int32_t)(((int64_t)out[i] * (gs >> 8)) >> 12); }
        return;
    }
    {                                           /* no louder than without: the grit and the rumble come on top of what is played (at 16,
                                                 * four times its peaks), so all of it steps back until its peaks are what went in */
        int32_t gt = ab_po > ab_pi && ab_po > 64 ? (int32_t)(((uint32_t)ab_pi << 12) / (uint32_t)ab_po) : 4096;
        gs = ab_gn << 8; ab_gn += (gt - ab_gn) >> 3; gd = ((ab_gn << 8) - gs) / (int32_t)n;
        if (d) { ab_pi -= ab_pi >> 3; ab_po -= ab_po >> 3; }   /* (ABYSS is being turned: the peaks of a moment ago say nothing: 50 ms) */
        else { ab_pi -= (ab_pi >> 9) + (ab_pi > 0); ab_po -= (ab_po >> 9) + (ab_po > 0); }   /* (the peaks: kept 3 s, a block at a time) */
    }
    for (i = 0; i < n; i++) {
        int32_t xl = out[2u * i], xr = out[2u * i + 1u], m, thr;
        xl = xl < 0 ? -xl : xl; xr = xr < 0 ? -xr : xr;
        m = xl > xr ? xl : xr;
        if (m > 60000) m = 60000;
        if (m > ab_pi) ab_pi = m;
        gs += gd;
        if (m > ab_env) ab_env = m; else ab_env -= (ab_env >> 12) + (ab_env > 0);   /* the level: up at once, down in 0.1 s */
        ab_renv += ((ab_env << 8) - ab_renv) >> 14;                                 /* and slowly, for the rumble: 0.4 s */
        thr = (ab_env * 11469) >> 15;
        for (c = 0; c < 2u; c++) {
            int32_t x = out[2u * i + c], cl = x > thr ? thr : x < -thr ? -thr : x, nf;
            cl -= (x * 14418) >> 15;                               /* (less the note itself: 0.44 of it is what a cut sine keeps) */
            ab_g1[c] += (((cl << 8) - ab_g1[c]) * 73) >> 10;       /* 500 Hz, twice */
            ab_g2[c] += (int32_t)(((int64_t)(ab_g1[c] - ab_g2[c]) * 73) >> 10);
            ab_n1[c] += ((((int32_t)rnd() >> 9) - ab_n1[c]) * 9) >> 9;   /* 120 Hz (the noise: +-2^22) */
            ab_n2[c] += (int32_t)(((int64_t)(ab_n1[c] - ab_n2[c]) * 9) >> 9);
            ab_n4[c] += (int32_t)(((int64_t)(ab_n2[c] - ab_n4[c]) * 9) >> 9);   /* (four times: 24 dB an octave, so it is a rumble and no hiss) */
            ab_n5[c] += (int32_t)(((int64_t)(ab_n4[c] - ab_n5[c]) * 9) >> 9);
            ab_n3[c] += (ab_n5[c] - ab_n3[c]) >> 8;                 /* and nothing under 27 Hz */
            x -= (x * (aa >> 2)) >> 15;                             /* what is played steps back a little: to 0.75 */
            nf = ab_g2[c];
            if (ab_hp) {
                ab_h1[c] += (int32_t)(((int64_t)(nf - ab_h1[c]) * ab_hp) >> 15); nf -= ab_h1[c];
                ab_h2[c] += (int32_t)(((int64_t)(nf - ab_h2[c]) * ab_hp) >> 15); nf -= ab_h2[c];
                ab_h3[c] += (int32_t)(((int64_t)(nf - ab_h3[c]) * ab_hp) >> 15); nf -= ab_h3[c];
            }
            x += (((nf >> 8) * AB_GRIT) * (aa >> 2)) >> 13;
            nf = (ab_n5[c] - ab_n3[c]) >> 8;
            x += (((nf * (ab_renv >> 12)) >> 8) * AB_RUMBLE * (aa >> 3)) >> 12;
            m = x < 0 ? -x : x;
            if (m > 240000) m = 240000;
            if (m > ab_po) ab_po = m;
            out[2u * i + c] = (int32_t)(((int64_t)x * (gs >> 8)) >> 12);
        }
    }
}

/* the way out: louder (for now, while we test in the emulator), then a soft clip, so a full chord in a full space
 * bends instead of breaking: y = x - x^3 / 6.75 up to 1.5 times full scale, flat above */
/* ---- DOOM (ALGORITHM): what WARP and COLOR do to the swarm, done to whatever plays. COLOR: the sound is folded
 * through a sine (first mixed in, then driven: to six times, where a sine comes out as eleven of its overtones).
 * WARP: each side's fold is pushed by what the other side just put out (the swarm's ring, of two): from a third up
 * the tone frays, at the top it is noise with the note in it. Both against the level played (so it is the same loud
 * or soft), and both from the one knob. A sine can put out no more than what went in; what it does do is fill a
 * sound out and make it bright, which the ear takes for loud: so what comes out is weighed as the ear would (what
 * is over 500 Hz counts four times) and set against what went in */
#define DM_FOLD 5320                            /* Q10 semitones over three quarters of the knob: 31 (six times) */
#define DM_WARP 38000                            /* the push at 16 (2^17: a full turn): 0.29 of one, where the swarm's ring is noise */
#define DM_FLOOR 1300                           /* Q12: 0.32 */
static volatile uint32_t p_doom;
static volatile uint32_t dm_hit;              /* counts the notes struck (nothing listens now) */
static int32_t dm_cur, dm_env, dm_last[2], dm_wi[2], dm_wo[2], dm_ein, dm_eout, dm_ea, dm_eb, dm_mk = 4096, dm_mg = 4096;
static inline int32_t dm_clip(int32_t t)        /* Q15: t - 4/27 t^3, flat (at 1) from 1.5 on: turned up, a square */
{
    t = t > 49152 ? 49152 : t < -49152 ? -49152 : t;
    return t - (int32_t)(((((int64_t)t * t) >> 15) * t >> 15) * 4855 >> 15);
}
static void doom(int32_t *out, uint32_t n)
{
    uint32_t i, c, cg, wk;
    int32_t d, mix, ms, mg;
    d = (int32_t)(p_doom * 1024u) - dm_cur;   /* (DOOM: 0..32) */
    dm_cur += d > 7 || d < -7 ? d / 8 : d;      /* (the last few units at once: it arrives, and at 0 it is off) */
    if (!dm_cur) {                              /* off: the level is still followed (so turning it on finds it), and the gain
                                                 * it had goes back to 1 smoothly */
        dm_mk = 4096; dm_last[0] = dm_last[1] = 0;
        mg = dm_mg; ms = mg < 4090 ? (((4096 - mg) >> 3) + 1) : 4096 - mg; dm_mg = mg + ms; ms /= (int32_t)n;
        for (i = 0; i < n; i++) {
            int32_t l = out[2u * i], r = out[2u * i + 1u], m = l < 0 ? -l : l;
            if (r > m) m = r; if (-r > m) m = -r;
            if (m > 60000) m = 60000;
            if (m > dm_env) dm_env = m; else dm_env -= (dm_env >> 12) + (dm_env > 0);
            if (ms) { mg += ms; out[2u * i] = (int32_t)(((int64_t)l * mg) >> 12); out[2u * i + 1u] = (int32_t)(((int64_t)r * mg) >> 12); }
            dm_wi[0] += ((l << 4) - dm_wi[0]) >> 4; dm_wi[1] += ((r << 4) - dm_wi[1]) >> 4;
            dm_wo[0] = dm_wi[0]; dm_wo[1] = dm_wi[1];
        }
        dm_ein = dm_eout = 0; dm_ea = dm_eb = 0;
        return;
    }
    d = dm_cur;
    mix = d * 4 > 32768 ? 32768 : d * 4;        /* 1..4: the folded sound comes in */
    cg = d > 8192 ? (uint32_t)(((uint64_t)32768u * pitch_q16(((d - 8192) * DM_FOLD) >> 10)) >> 16) : 32768u;   /* then driven: 1 .. 6 */
    wk = (uint32_t)(((int64_t)d * d >> 15) * DM_WARP >> 15) + (uint32_t)((d * (DM_WARP / 4)) >> 15);   /* the push: slowly at first */
    dm_ea += ((dm_ein >> 8) - dm_ea) >> 4;      /* what went in and what came out, weighed, over 0.1 s */
    dm_eb += ((dm_eout >> 8) - dm_eb) >> 4;
    dm_ein = dm_eout = 0;
    {
        int32_t m = dm_eb > 8 && dm_ea > 0 ? (int32_t)(((int64_t)dm_ea * 4096) / dm_eb) : 4096;
        m = m < DM_FLOOR ? DM_FLOOR : m > 4096 ? 4096 : m;   /* (never up; and not under a third: a low sine made bright would be gone) */
        dm_mk += (m - dm_mk) >> 5;              /* (0.2 s) */
    }
    mg = dm_mg; ms = (dm_mk - mg) / (int32_t)n;
    for (i = 0; i < n; i++) {
        int32_t x[2], y[2], m, T, inv;
        mg += ms;
        x[0] = out[2u * i]; x[1] = out[2u * i + 1u];
        m = x[0] < 0 ? -x[0] : x[0]; if (x[1] > m) m = x[1]; if (-x[1] > m) m = -x[1];
        if (m > 60000) m = 60000;
        if (m > dm_env) dm_env = m; else dm_env -= (dm_env >> 12) + (dm_env > 0);   /* the level: up at once, down in 0.1 s */
        T = dm_env < 256 ? 256 : dm_env;        /* (the same level in and out, sample by sample: what is not folded comes out as it went in) */
        inv = (32768 << 8) / T;
        for (c = 0; c < 2u; c++) {
            int32_t u = (int32_t)(((int64_t)x[c] * inv) >> 8), s, o, a;            /* against the level: Q15 */
            u = u > 32767 ? 32767 : u < -32767 ? -32767 : u;
            s = sine((uint32_t)u * cg + (uint32_t)dm_last[c ^ 1u] * wk);           /* folded, and pushed by the other side */
            y[c] = s;
            s = u + (int32_t)(((int64_t)(s - u) * mix) >> 15);
            o = x[c] + (int32_t)(((int64_t)(s - u) * T) >> 15);   /* (what the fold adds, back at the level played) */
            dm_wi[c] += ((x[c] << 4) - dm_wi[c]) >> 4;                              /* (500 Hz) */
            dm_wo[c] += ((o << 4) - dm_wo[c]) >> 4;
            a = x[c] - (dm_wi[c] >> 4); dm_ein += (x[c] < 0 ? -x[c] : x[c]) + 3 * (a < 0 ? -a : a);
            a = o - (dm_wo[c] >> 4); dm_eout += (o < 0 ? -o : o) + 3 * (a < 0 ? -a : a);
            out[2u * i + c] = (int32_t)(((int64_t)o * mg) >> 12);
        }
        dm_last[0] = y[0]; dm_last[1] = y[1];
    }
    dm_mg = mg;
}

/* ---- CHORALE (FX held + ALGORITHM): sympathetic strings. Eight resonators tuned to the Hijaz scale over the lowest note held
 * (its octave between 220 and 440 Hz), each ringing 0.7 s; everything played goes through them, and what in it lies on
 * a degree of the scale sets that string off: whatever the engine, it rings in the one key. A string is a point
 * turning in a circle that shrinks a little every sample (it cannot run away), pushed by the sound */
#define NCH 8u
#define CH_R 1073512388                         /* a sample's decay, Q30: 3 Hz wide (a singer is never on the dot) */
#define CH_IN 56                                /* what goes in, of 2^18: (1 - r) * 2^14 */
static volatile uint32_t p_chor;
static int32_t ch_cur, ch_re[NCH], ch_im[NCH], ch_c[NCH], ch_s[NCH];
static uint32_t ch_root;
static void chorale(int32_t *out, uint32_t n, uint32_t scale)
{
    uint32_t i, k, v, low = 0;
    int32_t wet;
    ch_cur += ((int32_t)(p_chor * 2048u) - ch_cur) / 4;
    for (v = 0; v < NV; v++) if (voice[v].gate && (!low || voice[v].inc < low)) low = voice[v].inc;
    if (low) low = (uint32_t)(((uint64_t)low * scale) >> 16);
    for (v = 0; v < NE; v++) if ((e_gate >> v & 1u) && e_cur[v] && (!low || e_cur[v] < low)) low = e_cur[v];   /* (LYR's voices too: they are tuned already) */
    if (low) {
        while (low && low < 21426000u) low <<= 1;   /* 220 Hz */
        while (low >= 42852000u) low >>= 1;
        ch_root = low;
    }
    if (!ch_root || (!ch_cur && !p_chor)) { for (k = 0; k < NCH; k++) ch_re[k] = ch_im[k] = 0; return; }
    for (k = 0; k < NCH; k++) {                 /* where each string turns to in a sample: r (cos w, sin w) */
        uint32_t w = (uint32_t)(((uint64_t)ch_root * MODEL_R[NMODEL - 1u][k]) >> 16);
        int64_t a = ((uint64_t)w * 51472u) >> 15, a2 = (a * a) >> 30;   /* the angle, radians Q30 (under 0.13: the series */
        int64_t q = a - ((((a2 * a) >> 30) * 10923) >> 16);                            /* is exact, sine() 0.1 % of full scale is not) */
        int64_t c = (1 << 30) - (a2 >> 1) + ((((a2 * a2) >> 30) * 2731) >> 16);
        ch_c[k] = (int32_t)((c * CH_R) >> 30); ch_s[k] = (int32_t)((q * CH_R) >> 30);
    }
    wet = ch_cur * 12;                          /* CHORALE 16: twelve times what rings (a partial is far below the note) */
    for (i = 0; i < n; i++) {
        int32_t x = (out[2u * i] + out[2u * i + 1u]) >> 1, l = 0, r = 0;
        x = (x > 32767 ? 32767 : x < -32767 ? -32767 : x) * CH_IN >> 4;
        for (k = 0; k < NCH; k++) {
            int32_t re = (int32_t)(((int64_t)ch_re[k] * ch_c[k] - (int64_t)ch_im[k] * ch_s[k]) >> 30) + x;
            ch_im[k] = (int32_t)(((int64_t)ch_re[k] * ch_s[k] + (int64_t)ch_im[k] * ch_c[k]) >> 30);
            ch_re[k] = re;
            if (k & 1u) { r += ch_im[k] >> 14; l += ch_im[k] >> 16; } else { l += ch_im[k] >> 14; r += ch_im[k] >> 16; }
        }
        out[2u * i] += (int32_t)(((int64_t)l * wet) >> 15);
        out[2u * i + 1u] += (int32_t)(((int64_t)r * wet) >> 15);
    }
}

/* the levellers. A chord, CHORALE, ABYSS on top of a full engine come to two and three times what one note does,
 * and a long SPACE piles its tail on top of that; nothing after has room for it. So where left or right passes the
 * mark, all of it steps back (in 20 ms) and comes back slowly (1.5 s): a hand on the fader. Twice: before the space
 * (LIM_T: it cuts off hard at full scale), and at the way out, after the gain (LIM_OUT: 0.8 of full scale).
 * The way out itself is straight up to 0.8 and only rounds what still gets past (a note's first few ms): it used to
 * bend from nothing, and a bell or a cluster through a bend is false notes between its own (measured: 23 dB under
 * a BELL with a long SPACE, most of it under 200 Hz: a growl) */
#define LIM_T 18000
#define LIM_OUT 23600                           /* (0.9 dB under where the way out begins to round) */
#define LIM_HOLD 172u                           /* blocks: 1 s */
typedef struct { int32_t env; uint32_t g, hold; } lim_t;   /* the level it has seen (held 1 s, then it forgets in 1.5 s), the gain now (Q16) */
static lim_t lim_in = {0, 65536u, 0}, lim_out = {0, 65536u, 0};
/* A save erases flash with the interrupts off, about 50 ms: no sound is made meanwhile. It used to come by itself,
 * two seconds after a change once no note sounded, and with a tail still in the space it cut a hole into it: a pop
 * a second after the key was let go (heard on the first real FM-1; the emulator's erase takes no time). Now nothing
 * is saved by itself: SAVE held half a second saves (the screen says SAVED; the button is lit while something is not
 * saved). Where something still comes out then, the way out is closed softly, the save made, and opened again */
static volatile uint32_t sv_duck, sv_still, sv_shut;   /* close it; blocks of silence in a row; blocks it has been shut */
static int32_t sv_gain = 32768;
/* The gain is where the loudest moment of the last second and a half would just fit, and it goes there smoothly
 * (20 ms): it used to drop while the signal was over the mark, sample by sample, and a low note stays over it for
 * milliseconds a swing, so the gain fell by a third within one swing: a thump about 40 Hz, at every swell of a
 * loud low sound (BELL, GONG, PLATE, HIJAZ under a wind). What gets past in those 20 ms the way out rounds off */
/* The one at the way out looks ahead: what it lets out is 23 ms old (LA_N), so its gain is down (in 12 ms) before
 * the crest that asked for it is there. Without that the first crest of anything new and louder went out whole and
 * was rounded: a thud when MODEL came to HIJAZ (5 dB more than a body), a tick at a hard strike into a full sound */
#define LA_N 1024u
static int32_t la_buf[2u * LA_N];
static uint32_t la_w;
static void limiter(int32_t *out, uint32_t n, lim_t *lm, int32_t thr, uint32_t ahead)
{
    uint32_t i, g = lm->g, tg, sh = ahead ? 9u : 10u;
    int32_t pk = 0;
    for (i = 0; i < 2u * n; i++) { int32_t a = out[i] < 0 ? -out[i] : out[i]; if (a > pk) pk = a; }
    /* It used to begin forgetting at once, so the gain crept up between the crests of a sound that stays loud (a
     * long RING: degrees beating against each other, a crest every so often), and every crest a little over the
     * last went out before the gain was down: rounded at the way out, one swing at a time, 156 times a minute with
     * HIJAZ at RING 32 (a crackle). Now the level stands for a second after any crest that comes near it */
    if (pk > lm->env) lm->env = pk;
    if (pk >= lm->env - (lm->env >> 3)) lm->hold = LIM_HOLD;
    else if (lm->hold) lm->hold--;
    else lm->env -= (lm->env >> 8) + (lm->env > 0);   /* (a block at a time: 1.5 s) */
    tg = lm->env > thr ? (uint32_t)(((uint32_t)thr << 14) / ((uint32_t)lm->env >> 2)) : 65536u;   /* thr / env, Q16 */
    if (tg > 65536u) tg = 65536u;
    for (i = 0; i < n; i++) {
        g = (uint32_t)((int32_t)g + (((int32_t)tg - (int32_t)g) >> sh));
        if (ahead) {
            int32_t a = la_buf[la_w], b = la_buf[la_w + 1u];
            la_buf[la_w] = out[2u * i]; la_buf[la_w + 1u] = out[2u * i + 1u];
            out[2u * i] = a; out[2u * i + 1u] = b;
            la_w = (la_w + 2u) & (2u * LA_N - 1u);
        }
        out[2u * i] = (int32_t)(((int64_t)out[2u * i] * g) >> 16);
        out[2u * i + 1u] = (int32_t)(((int64_t)out[2u * i + 1u] * g) >> 16);
    }
    lm->g = g;
}

#define OUT_GAIN 3                              /* in halves: 1.5 times. It was 2, set by ear in the emulator; on the real FM-1 that was about a quarter too loud */
static inline int32_t out_clip(int32_t x)       /* straight to 0.8 of full scale; from there to 1.2 it rounds off to full scale (no corner), flat above */
{
    int32_t a = x < 0 ? -x : x, t;
    if (a <= 26214) return x;
    if (a >= 39320) return x < 0 ? -32767 : 32767;
    t = a - 26214;                              /* 0 .. 13106 */
    a = 26214 + t - (t * t) / 26212;   /* (a parabola: slope 1 where it starts, 0 where it ends) */
    return x < 0 ? -a : a;
}

static void app_audio_body(int32_t *out, uint32_t n)
{
    uint32_t v, i, k, scale, sp = p_spread;
    int32_t wd = (int32_t)(WARP_K[p_warp] - warp_cur), wstep, cd = (int32_t)(COLOR_G[p_color] - color_cur), cstep;
    int32_t pitch, vol, vol_all, att = att_step, rel = rel_step, drift = (int32_t)p_drift, hd, ha, hk, hsub, lg[3], ma;
    clock_audio(n);                             /* the transport first: its ticks for this block */
    pitch = bend_q12() + wheel_q12;
    vib_ph += 137130000u;                       /* the mod wheel's vibrato: 5.5 Hz (2^32 * 5.5 * 256 / 44100 a block) */
    pitch += (sine(vib_ph) * (int32_t)midi_mod) >> 11;   /* up to +-1/2 semitone (32767 * 127 >> 11 = 2031) */
    scale = pitch_q16(pitch);
    vol = midi_vol_q15();
    wd = wd > 7 || wd < -7 ? wd / 8 : wd;        /* this block: an eighth of the way, in a straight line frame by frame */
    wstep = wd / (int32_t)n;
    cd = cd > 7 || cd < -7 ? cd / 8 : cd;
    cstep = cd / (int32_t)n;
    hd = (int32_t)(p_horn * 2048u) - (int32_t)horn_cur;
    horn_cur += (uint32_t)(hd > 7 || hd < -7 ? hd / 8 : hd);
    ha = (int32_t)horn_cur;
    hk = (ha * HORN_FB) >> 15;
    hd = (int32_t)(p_mass * 2048u) - (int32_t)mass_cur;
    mass_cur += (uint32_t)(hd > 7 || hd < -7 ? hd / 8 : hd);
    ma = (int32_t)mass_cur;
    lg[0] = (ma > 12288 ? 12288 : ma) * 32768 / 12288;                              /* to 1 */
    lg[1] = (ma < 8192 ? 0 : ma > 22528 ? 14336 : ma - 8192) * 22938 / 14336;       /* to 0.7 */
    lg[2] = (ma < 18432 ? 0 : ma - 18432) * 16384 / 14336;                          /* to 0.5 */
    vol_all = vol;                              /* (MASS and HORN are the swarm's alone: the others play at the level as it is) */
    vol = (vol * (32768 - ((ma * 11469) >> 15))) >> 15;                             /* all of it: 0.65 of the level */
    hsub = ha;                                  /* the octave below: up to as loud as one oscillator */
    ab_low = 0;
    eng_on = 0;
    for (v = 0; v < NV; v++) if (g_kill >> v & 1u) {   /* (the guard took this note out: gone in a fifth of a second, whatever its RELEASE) */
        int32_t a = voice[v].amp;
        voice[v].gate = 0;
        a -= (a >> 3) + 1024; voice[v].amp = a > 0 ? a : 0;
        if (a <= 0) g_kill &= ~(1u << v);
    }
    for (v = 0; v < NV; v++) {                  /* every voice plays in the engine it was started in. One that has changed
                                                 * hands (it was silent, or as good as) starts clean: nothing of the other's rings on */
        uint32_t e = voice[v].eng;
        if (e != v_eng[v]) {
            v_eng[v] = (uint8_t)e;
            voice[v].amp = 0; voice[v].me = 0; voice[v].mst = 0;
            for (k = 0; k < NMODE; k++) { cv[v].e[k] = 0; cv[v].nz[k] = 0; cv[v].sk[k] = 0; cv[v].ck[k] = 0; }
            for (k = 0; k < GM; k++) gv[v].y1[k] = gv[v].y2[k] = 0;
            gv[v].pe = gv[v].vs = gv[v].fdc = gv[v].dq = 0; gv[v].pg = -1;
            for (k = 0; k < 4u; k++) hv[v].lp[k] = 0;
            for (k = 0; k < 3u; k++) hv[v].ri[k] = hv[v].rq[k] = 0;
            for (k = 0; k < GNG; k++) gg[v][k].on = 0;
        }
        if (voice[v].amp || voice[v].gate) eng_on |= 1u << e;
    }
    for (v = 0; v < NV; v++) {                  /* the swarm first (its horn's body is the swarm's alone), the others on top */
        uint32_t base = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16);   /* (int64 multiply: fine) */
        uint32_t ph[NOSC], st[NOSC];
        int32_t amp = voice[v].amp, g = voice[v].gate << 8, last[NOSC], oa[NOSC];
        uint32_t wk = warp_cur, cg = color_cur, sph = voice[v].sph, sst;
        int32_t fb[NOSC], sfb = voice[v].sfb, lfb[NLAY], ll[NLAY];
        uint32_t lph[NLAY], lst[NLAY];
        if (voice[v].eng || (!amp && !g))
            continue;                           /* silent, or another engine's: costs nothing */
        for (k = 0; k < NOSC; k++) {            /* once a block: where each oscillator is, and how loud */
            uint32_t t = (uint32_t)(((uint64_t)base * SPREAD_RATIO[sp][k]) >> 16);
            if (!(rnd() & 127u)) voice[v].tp[k] = (int32_t)(rnd() >> 16) - 32768;   /* a new place to wander to, every 0.7 s or so */
            if (!(rnd() & 127u)) voice[v].ta[k] = (int32_t)(rnd() >> 16) - 32768;
            voice[v].wp[k] += (voice[v].tp[k] - voice[v].wp[k]) >> 7;
            voice[v].wa[k] += (voice[v].ta[k] - voice[v].wa[k]) >> 7;
            t += (uint32_t)(((int32_t)SPREAD_DET[sp] * DET_W[k]) >> 8);
            t += (uint32_t)(int32_t)(((int64_t)t * (voice[v].wp[k] * drift)) >> 26);
            voice[v].cur[k] = amp ? voice[v].cur[k] + (uint32_t)((int32_t)(t - voice[v].cur[k]) >> 3) : t;   /* (a glide of 50 ms; a new note: there at once) */
            st[k] = voice[v].cur[k];
            ph[k] = voice[v].ph[k];
            last[k] = voice[v].last[k];
            fb[k] = voice[v].fb[k];
            oa[k] = 32767 - (((voice[v].wa[k] + 32768) * drift * 716) >> 15);   /* DRIFT 16: down to 0.3 */
        }
        sst = base >> 1;
        if (ma) {
            uint32_t t = base >> 1, d = (t * 3u) >> 10;                 /* +-5 cents */
            lst[0] = t - d; lst[1] = t + d;
            t = base << 1; d = t >> 8;                                  /* +-7 cents */
            lst[2] = t + d; lst[3] = t - d;
            t = base * 3u; d = (t >> 10) * 5u;                          /* +-8 cents */
            lst[4] = t - d; lst[5] = t + d;
            for (k = 0; k < NLAY; k++) { lph[k] = voice[v].lph[k]; lfb[k] = voice[v].lfb[k]; ll[k] = voice[v].ll[k]; }
        }
        for (i = 0; i < n; i++) {
            int32_t o[NOSC], a, b, hv, l, r;
            wk += (uint32_t)wstep;
            cg += (uint32_t)cstep;
            if (amp < g) { amp += att; if (amp > g) amp = g; }
            else if (amp > g) { amp -= rel; if (amp < g) amp = g; }
            hv = (hk * (5000 + (amp >> 8))) >> 14;   /* 0.3 of it when silent, all of it at full level */
            for (k = 0; k < NOSC; k++) {
                int32_t s;
                ph[k] += st[k];
                s = sine(ph[k] + (uint32_t)last[(k + 1u) & 3u] * wk + (uint32_t)(fb[k] * hv));
                fb[k] = (fb[k] + s) >> 1;
                if (cg >= 32768u) s = sine((uint32_t)s * cg);
                else if (cg) s += ((sine((uint32_t)s << 15) - s) * (int32_t)cg) >> 15;
                last[k] = s;
                o[k] = (s * oa[k]) >> 15;
            }
            if (sp < 9u) { l = (o[0] + o[3]) << 4; r = (o[1] + o[2]) << 4; }   /* one pitch: two hard left, two hard right */
            else {                              /* a chord: the first two far apart, the others (often the octaves) nearer the middle */
                l = 15 * o[0] + o[1] + 5 * o[2] + 11 * o[3];
                r = o[0] + 15 * o[1] + 11 * o[2] + 5 * o[3];
            }
            a = b = 0;
            if (ma) {
                for (k = 0; k < NLAY; k++) {
                    int32_t s;
                    lph[k] += lst[k];
                    s = sine(lph[k] + (uint32_t)ll[k ^ 1u] * wk + (uint32_t)(lfb[k] * hv));   /* WARP: each pair pushes each other */
                    lfb[k] = (lfb[k] + s) >> 1;
                    if (cg >= 32768u) s = sine((uint32_t)s * cg);                              /* COLOR: as the four */
                    else if (cg) s += ((sine((uint32_t)s << 15) - s) * (int32_t)cg) >> 15;
                    ll[k] = s;
                    o[k & 1u] = (s * lg[k >> 1]) >> 15;
                    if (k == 1u) { l += 11 * o[0] + 5 * o[1]; r += 5 * o[0] + 11 * o[1]; }   /* (the low pair: nearer the middle) */
                    else if (k & 1u) { l += 14 * o[0] + 2 * o[1]; r += 2 * o[0] + 14 * o[1]; }
                }
            }
            if (ha) {
                int32_t s;
                sph += sst;
                s = sine(sph + (uint32_t)(sfb * hv));
                sfb = (sfb + s) >> 1;
                s = (s * hsub) >> 15;
                a = b = s;
            }
            out[2u * i] += (((((l >> 5) + (a >> 1)) * (amp >> 8)) >> 15) * vol) >> 15;
            out[2u * i + 1u] += (((((r >> 5) + (b >> 1)) * (amp >> 8)) >> 15) * vol) >> 15;
        }
        for (k = 0; k < NOSC; k++) { voice[v].ph[k] = ph[k]; voice[v].last[k] = last[k]; voice[v].fb[k] = fb[k]; }
        voice[v].sph = sph; voice[v].sfb = sfb;
        if (ma) for (k = 0; k < NLAY; k++) { voice[v].lph[k] = lph[k]; voice[v].lfb[k] = lfb[k]; voice[v].ll[k] = ll[k]; }
        voice[v].amp = amp;
    }
    warp_cur += (uint32_t)(wstep ? wstep * (int32_t)n : wd);   /* (the last few units at once: it arrives) */
    color_cur += (uint32_t)(cstep ? cstep * (int32_t)n : cd);
    if (ha && (eng_on & 1u)) {                  /* the horn's body */
        for (i = 0; i < 2u * n; i++) {
            uint32_t c = i & 1u;
            int32_t x = out[i] << 6, hi;
            hf_lo[c] += (int32_t)(((int64_t)hf_bd[c] * 1027) >> 15);          /* 220 Hz, Q 2 */
            hi = x - hf_lo[c] - (hf_bd[c] >> 1);
            hf_bd[c] += (int32_t)(((int64_t)hi * 1027) >> 15);
            hl_lo[c] += (int32_t)(((int64_t)hl_bd[c] * 4198) >> 15);          /* 900 Hz, Q 0.8 */
            hi = x - hl_lo[c] - (int32_t)(((int64_t)hl_bd[c] * 40960) >> 15);
            hl_bd[c] += (int32_t)(((int64_t)hi * 4198) >> 15);
            x += (int32_t)(((int64_t)(hl_lo[c] - x) * ha) >> 15);             /* the top goes */
            x += (int32_t)(((int64_t)hf_bd[c] * ha) >> 15);                   /* the body comes: + 10 dB at 220 Hz */
            x -= (int32_t)(((int64_t)x * ha) >> 17);                          /* (and as loud as before: - 2.5 dB) */
            out[i] = (x + 32) >> 6;
        }
    } else hf_lo[0] = hf_lo[1] = hf_bd[0] = hf_bd[1] = hl_lo[0] = hl_lo[1] = hl_bd[0] = hl_bd[1] = 0;
    vol = vol_all;
    if (eng_on & 2u) engine_b(out, n, scale, vol, att, rel, drift);
    if (eng_on & 4u) engine_c(out, n, scale, vol, att, rel, drift);
    if (eng_on & 8u) engine_d(out, n, scale, vol, att, rel, drift);
    {                                           /* LYR: its eight voices are its own (not of the four) */
        uint32_t ea = e_gate || p_engine == 4u;
        for (k = 0; k < NE && !ea; k++) ea = e_amp[k] != 0;
        if (ea) engine_e(out, n, scale, vol, att, rel, drift);
    }
    engine_f(out, n, scale, vol, att, rel, drift);   /* (it rests by itself, once its filter has rung out) */
    if (eng_on & 64u) engine_g(out, n, scale, vol, att, rel, drift);
    d_wake();
    if (eng_on & 128u) engine_h(out, n, scale, vol, att, rel, drift);
    engine_i(out, n, scale, vol, att, rel, drift);   /* (always: it listens to the others)*/
    abyss(out, n);
    doom(out, n);
    chorale(out, n, scale);
    limiter(out, n, &lim_in, LIM_T, 0);
    fx_process(out, n);
    for (i = 0; i < 2u * n; i++) out[i] = (out[i] * OUT_GAIN) / 2;
    limiter(out, n, &lim_out, LIM_OUT, 1);
    for (i = 0; i < 2u * n; i++) out[i] = out_clip(out[i]);
    {                                           /* for the save (see app_main): how long nothing has come out, and the way out
                                                 * closed and opened again, 35 ms each way */
        int32_t pk = 0, g0 = sv_gain, g1 = sv_duck ? g0 - 5462 : g0 + 5462, dg;
        for (i = 0; i < 2u * n; i++) { int32_t a = out[i] < 0 ? -out[i] : out[i]; if (a > pk) pk = a; }
        sv_still = pk < 24 ? (sv_still < 60000u ? sv_still + 1u : sv_still) : 0u;
        g1 = g1 < 0 ? 0 : g1 > 32768 ? 32768 : g1;
        if (g0 != 32768 || g1 != 32768) {
            dg = (g1 - g0) / (int32_t)n;
            for (i = 0; i < n; i++) { int32_t g = g0 + dg * (int32_t)i; out[2u * i] = (out[2u * i] * g) >> 15; out[2u * i + 1u] = (out[2u * i + 1u] * g) >> 15; }
        }
        sv_gain = g1;
        sv_shut = g1 ? 0u : sv_shut + 1u;
    }
    for (i = 0; i < n && click_left; i++) {     /* the click */
        int32_t s;
        if (click_wait) { click_wait--; continue; }
        click_ph += click_inc;
        s = sine(click_ph) * (int32_t)click_left / 1060;   /* (fades out) */
        out[2u * i] += s;
        out[2u * i + 1u] += s;
        click_left--;
    }
}
/* How much of its time the sound takes (the GLOBAL page shows it): a block of n frames has n / 44100 s, 544 ticks of the
 * 24 MHz counter a frame. Past 100 % the block comes late and the sound breaks; what the screen and the keys need
 * comes on top. ld_avg: the mean over a second or so, ld_pk: the worst block since the screen last asked */
static volatile uint32_t ld_avg, ld_pk;         /* Q8 percent */
#if defined(DRONE_HOST) || defined(DRONE_PLUGIN)
#define LOAD_T() 0u
#else
#define LOAD_T() fm1_ticks()
#endif
static uint32_t g_oth(uint32_t eng)             /* the notes the other engines play, as LAYERS notes (one of CHOIR: two; LYR, all of it: two) */
{
    uint32_t v, c = 0;
    for (v = 0; v < NV; v++) if (voice[v].eng != eng && (voice[v].amp || voice[v].gate)) c += voice[v].eng == 3u ? 2u : 1u;
    if (eng != 4u && e_gate) c += 2u;
    return c;
}
static void app_audio(int32_t *out, uint32_t n)
{
    static uint32_t cool, calm, hold = 520u, since = 100000u;
    uint32_t t0 = LOAD_T(), d;
    app_audio_body(out, n);
    d = LOAD_T() - t0;
    d = n ? (d * 47u) / n : 0u;                 /* 100 * 256 / 544.2 = 47.04: Q8 percent */
    if (d > ld_pk) ld_pk = d;
    ld_avg += (uint32_t)((int32_t)(d - ld_avg) / 64);
    if (since < 100000u) since++;               /* the guard's steps (see g_eco) */
    if (cool) cool--;
    if (d > 20480u) {                           /* over 80 %: a step up now (then four blocks for it to tell) */
        calm = 0;
        if (!cool && g_eco < 4u) {
            g_eco += d > 25600u && g_eco < 3u ? 2u : 1u; cool = 3;   /* (over 100 %: two steps) */
            if (since < 700u && hold < 10000u) hold *= 2u;   /* (it had only just come down: stay up longer this time) */
        } else if (!cool && !g_kill) {          /* all the steps taken and still over: the note that came last goes */
            uint32_t v, pick = NV, best = 0;
            for (v = 0; v < NV; v++) if (voice[v].gate && voice[v].age >= best) { best = voice[v].age; pick = v; }
            if (pick < NV) { g_kill |= 1u << pick; full_hit++; }
            cool = 20;
        }
    } else if (d < 16900u) {                    /* under 66 % for three seconds (or what it has grown to): a step down */
        if (++calm > hold) { calm = 0; if (g_eco) { g_eco--; since = 0; } else hold = 520u; }
    } else calm = 0;
}

/* ---- notes (main loop) */
static const uint32_t INC_C9[12] = {            /* MIDI 120..131 (C9..B9); lower octaves shift right */
    815363807u, 863847862u, 915214929u, 969636441u, 1027294024u, 1088380105u,
    1153098554u, 1221665363u, 1294309365u, 1371273005u, 1452813141u, 1539201906u};
static uint32_t ages;

static void play(uint32_t note, uint32_t vel)
{
    uint32_t v, pick = NV, best = 0xFFFFFFFFu, e = p_engine;
    if (note > 127u || !vel) return;
    if (e == 4u) { if (e_sensor(note) < NE) e_gate |= 1u << e_sensor(note); return; }   /* LYRA: a white key is a sensor */
    for (v = 0; v < NV; v++) {                  /* the same note of this engine, else a silent voice, else one fading in this
                                                 * engine, else one fading in another (it is cut: the others ring on). A voice
                                                 * that is held is never taken: a note of the drone would go without a word */
        uint32_t score;
        if (voice[v].gate) { if (voice[v].note != note || voice[v].eng != e) continue; score = 0u; }
        else if (!voice[v].amp) score = 1u;
        else score = (voice[v].eng == e ? 0x10000000u : 0x40000000u) + (uint32_t)voice[v].amp;
        if (score < best) { best = score; pick = v; }
    }
    if (pick >= NV) { full_hit++; return; }     /* all four held: it does not sound (the screen says so) */
    /* The guard, before the note and not after it: a note that was let in and then taken out again was heard as a short
     * loud knock (it had begun, the blocks around it came late, and it was cut). So where the engines are thinned nearly
     * all the way and the processor is still over 62 % busy, the note is not begun at all (FULL); and where it is over
     * 45 %, the engines are thinned two steps ahead of the note, not after the first late block (they come back by
     * themselves, a step every three calm seconds) */
    if (!voice[pick].gate && ld_avg) {
        if (g_eco >= 3u && ld_avg > 15872u) { full_hit++; return; }
        if (ld_avg > 11520u) { uint32_t s2 = g_eco + 2u; g_eco = s2 > 4u ? 4u : s2; }
    }
    voice[pick].eng = (uint8_t)e;
    voice[pick].note = (uint8_t)note;
    voice[pick].age = ++ages;
    voice[pick].inc = INC_C9[note % 12u] >> (10u - note / 12u);
    dm_hit++;
    voice[pick].gate = (int32_t)(vel * 90u);    /* 127 -> 11430: four notes stay under full scale */
}
static void stop(uint32_t note)
{
    uint32_t v, any = 0;
    if (p_engine == 4u) { if (note < 128u && e_sensor(note) < NE) e_gate &= ~(1u << e_sensor(note)); return; }
    for (v = 0; v < NV; v++)                    /* this engine's; if it has none of that note (PRESETS was turned meanwhile), whoever's */
        if (voice[v].note == note && voice[v].gate && voice[v].eng == p_engine) { voice[v].gate = 0; any = 1; }
    for (v = 0; v < NV && !any; v++)
        if (voice[v].note == note)
            voice[v].gate = 0;
}
static int sounding(uint32_t note)              /* a voice of this engine holds this note (HOLD: the key then ends it) */
{
    uint32_t v;
    if (p_engine == 4u) return e_sensor(note) < NE && (e_gate >> e_sensor(note) & 1u);
    for (v = 0; v < NV; v++)
        if (voice[v].gate && voice[v].note == note && voice[v].eng == p_engine) return 1;
    return 0;
}
static void all_off(void)
{
    uint32_t v;
    e_gate = 0;
    for (v = 0; v < NV; v++)
        voice[v].gate = 0;
}
static int quiet(void)                          /* nothing sounds, not even a release */
{
    uint32_t v;
    for (v = 0; v < NV; v++)
        if (voice[v].gate || voice[v].amp) return 0;
    if (e_gate) return 0;
    for (v = 0; v < NE; v++) if (e_amp[v]) return 0;
    return 1;
}

#include "kit_link.h"                           /* the FM-1 as the VIBE FM's controller */
#include "kit_mirror.h"                         /* FM-1 Mirror: the screen on a computer */
#define BACKUP_STOP() (all_off(), clock_stop())
#include "kit_backup.h"                         /* the backup page: settings, blobs, slots to a file and back */

/* ---- what survives a power-off (add yours, up to SECTOR_MAX bytes) */
#define SET_VER 37u
static struct { uint8_t oct, ch, ver, sync_int, tempo, click, link, pad, spread, warp, color, drift, att, rel, space, dark, size, horn, mass, eng, bsub, bbed, bair, bmetal, btone, abyss, cmodel, cring, cdust, cbright, csub, dvowel, dchoir, dbreath, dmove, dthroat, dharm, dghost, doom, esharp, efm, etime, efb, esrc, emix, erate, edepth, etune[8], edrive, edist, eslot, eslots[8][8], fshape, fdet, fcut, fres, fmode, frate, fdepth, fnoise, fint, fdrive, fsync, fpwm, fpwr, gbody, gexc, gpress, gdamp, gscale, hch, hpa, hbr, hmo, htim, hdet, hstr, hgla, htide, igr, iden, ispr, isca, isrc, iscan, irev, ishp, ilock, lights; } set = {0, 0, SET_VER, 0, 120, 0, 0, 0, 5, 0, 8, 3, 3, 5, 12, 0, 7, 0, 8, 0, 0, 12, 10, 6, 12, 0, 0, 20, 4, 8, 8, 12, 10, 0, 8, 6, 0, 0, 0, 3, 4, 9, 9, 0, 10, 3, 5, {0, 1, 56, 57, 96, 98, 120, 152}, 0, 12, 0, {{0}}, 16, 4, 14, 6, 0, 2, 4, 0, 2, 0, 0, 0, 4, 0, 0, 8, 10, 8, 10, 10, 6, 8, 8, 8, 0, 8, 6, 10, 10, 6, 0, 0, 8, 0, 0, 0, 4};
static void set_c_defaults(void) { set.cmodel = 0; set.cring = 20; set.cdust = 4; set.cbright = 8; set.csub = 8; }   /* harmonics, ringing 5 s or so */
static void set_d_defaults(void) { set.dvowel = 12; set.dchoir = 10; set.dbreath = 0; set.dmove = 8; set.dthroat = 6; set.dharm = 0; set.dghost = 0; }   /* between O and A, a low throat */
static void set_slot_defaults(void)             /* eight tunings to start from, in eighths of a semitone over C */
{
    static const uint8_t T[8][8] = {
        {0, 1, 56, 57, 96, 98, 120, 152},       /* C, G, C, E flat, G: each pair a hair apart */
        {0, 1, 56, 57, 96, 97, 152, 192},       /* fifths and octaves only */
        {0, 8, 24, 40, 56, 64, 80, 96},         /* the Phrygian scale */
        {0, 8, 32, 40, 56, 64, 80, 96},         /* Hijaz (the CHORALE's) */
        {0, 1, 2, 3, 96, 97, 98, 99},           /* one note and its octave, beating */
        {0, 96, 152, 192, 223, 248, 153, 97},   /* the harmonics of C, 1 to 6 */
        {0, 48, 49, 88, 96, 144, 145, 184},     /* tritones and sevenths */
        {0, 56, 96, 120, 136, 176, 216, 248}};  /* a wide minor eleventh */
    uint32_t j, k;
    for (j = 0; j < 8u; j++) for (k = 0; k < 8u; k++) set.eslots[j][k] = T[j][k];
    set.eslot = 0;
}
static void set_e_defaults(void)                /* C, G, C, E flat, G: each pair a hair apart */
{
    static const uint8_t T[8] = {0, 1, 56, 57, 96, 98, 120, 152};
    uint32_t k;
    set.esharp = 3; set.efm = 4; set.etime = 9; set.efb = 9; set.esrc = 0; set.emix = 10; set.erate = 3; set.edepth = 5; set.edrive = 0; set.edist = 12;
    for (k = 0; k < 8u; k++) set.etune[k] = T[k];
    set_slot_defaults();
}
static void set_f_defaults(void) { set.fshape = 16; set.fdet = 4; set.fcut = 14; set.fres = 6; set.fmode = 0; set.frate = 2; set.fdepth = 4; set.fnoise = 0; set.fint = 2; set.fdrive = 0; set.fsync = 0; set.fpwm = 0; set.fpwr = 4; }   /* a saw, a slow beat, the filter half shut */
static void set_i_defaults(void) { set.igr = 10; set.iden = 10; set.ispr = 6; set.isca = 0; set.isrc = 0; set.iscan = 8; set.irev = 0; set.ishp = 0; set.ilock = 0; }   /* a soft cloud of what plays */
static void set_h_defaults(void) { set.hch = 10; set.hpa = 10; set.hbr = 6; set.hmo = 8; set.htim = 8; set.hdet = 8; set.hstr = 0; set.hgla = 8; set.htide = 6; }   /* all three, half bright, moving */
static void set_g_defaults(void) { set.gbody = 0; set.gexc = 0; set.gpress = 8; set.gdamp = 10; set.gscale = 8; }   /* a rubber ball over a gong */
static void set_defaults(void)                  /* the sound as it comes: detuned 0.5 Hz, a little colour and drift, SPACE 30 s, SIZE 8 */
{
    set.spread = 5; set.warp = 0; set.color = 8; set.drift = 3; set.att = 3; set.rel = 5; set.space = 12; set.dark = 0; set.size = 7; set.horn = 0; set.mass = 8;
    set.lights = 4;
    set.eng = 0; set.bsub = 16; set.bbed = 12; set.bair = 10; set.bmetal = 6; set.btone = 12; set.abyss = 0;
    set_c_defaults(); set_d_defaults(); set_e_defaults(); set_f_defaults(); set_g_defaults(); set_h_defaults(); set_i_defaults();
}

static void set_check(void)
{
    if ((int8_t)set.oct < -3 || (int8_t)set.oct > 3) set.oct = 0;
    if (set.ch > 16u) set.ch = 0;
    if (set.lights > 8u) set.lights = 4;
    if (set.tempo < 40u || set.tempo > 240u) set.tempo = 120;
    set.sync_int &= 1u; set.click &= 1u;
    if (set.link > 1u) set.link = 0;            /* (CONTROL is never where a power-on starts) */
    if (set.spread >= NSPREAD || set.warp >= NWARP || set.color >= NCOLOR || set.drift >= NAMT || set.horn >= NAMT || set.mass >= NAMT || set.eng >= NENG || set.bsub >= NAMT || set.bbed >= NAMT || set.bair > 32u || set.bmetal >= NAMT || set.btone > 32u || set.abyss >= NAMT || set.att >= NTIME || set.rel >= NTIME) set_defaults();
    if (set.cmodel >= NMODEL || set.cring >= NRING || set.cdust >= NAMT || set.cbright >= NAMT || set.csub >= NAMT) set_c_defaults();
    if (set.dvowel > 32u || set.dchoir >= NAMT || set.dbreath >= NAMT || set.dmove >= NAMT || set.dthroat >= NAMT || set.dharm >= NAMT || set.dghost >= NAMT) set_d_defaults();
    if (set.esharp >= NAMT || set.efm >= NAMT || set.etime >= NAMT || set.efb >= NAMT || set.esrc >= NAMT || set.emix >= NAMT || set.erate >= NAMT || set.edepth >= NAMT || set.edrive >= NAMT || set.edist >= NAMT) set_e_defaults();
    if (set.eslot > 7u) set.eslot = 0;
    if (set.fshape > 32u || set.fdet >= NAMT || set.fcut > 32u || set.fres >= NAMT || set.fmode >= NAMT || set.frate >= NAMT || set.fdepth >= NAMT || set.fnoise >= NAMT || set.fint > 6u || set.fdrive >= NAMT || set.fsync >= NAMT || set.fpwm >= NAMT || set.fpwr >= NAMT) set_f_defaults();
    if (set.gbody >= NBODY || set.gexc > 16u || set.gpress >= NAMT || set.gdamp >= NAMT || set.gscale >= NAMT) set_g_defaults();
    if (set.hch >= NAMT || set.hpa >= NAMT || set.hbr >= NAMT || set.hmo >= NAMT || set.htim >= NAMT || set.hdet >= NAMT || set.hstr >= NAMT || set.hgla >= NAMT || set.htide >= NAMT) set_h_defaults();
    if (set.igr >= NAMT || set.iden >= NAMT || set.ispr >= NAMT || set.isca >= NAMT || set.isrc > 1u || set.iscan >= NAMT || set.irev >= NAMT || set.ishp >= NAMT || set.ilock > 1u) set_i_defaults();
    if (set.space >= FX_NSPACE) set.space = 12;
    if (set.dark >= NAMT) set.dark = 0;       /* (this byte was DARK: now CHORALE) */
    if (set.doom > 32u) set.doom = 0;
    if (set.size >= FX_NSIZE) set.size = 7;
}
static void set_load(void)
{
    if (!settings_load(&set, sizeof set) && set.ver == SET_VER) ;
    else if (!settings_load(&set, 158u) && set.ver == 36u) { set.ver = SET_VER; set.lights = 4; }   /* before the backlight */
    else if (!settings_load(&set, 158u) && set.ver == 35u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; }   /* before LAYERS' SUB had a level (that byte was BEAT): all of it, as it sounded */
    else if (!settings_load(&set, 149u) && set.ver == 34u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); }   /* before engine I */
    else if (!settings_load(&set, 140u) && set.ver == 33u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); }   /* before engine H */
    else if (!settings_load(&set, 140u) && set.ver == 32u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; }   /* before RESON woke as HARMONIC: whatever was saved, it starts there once */
    else if (!settings_load(&set, 140u) && set.ver == 31u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); }   /* before DOOM had 32 steps: what was saved keeps its sound */
    else if (!settings_load(&set, 140u) && set.ver == 30u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; }   /* before DRIFT came at 3: whatever was saved, it starts there once */
    else if (!settings_load(&set, 140u) && set.ver == 29u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.btone = (uint8_t)(set.btone * 2u); }   /* before BOW had 32 steps: what was saved keeps its sound */
    else if (!settings_load(&set, 140u) && set.ver == 28u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); }   /* before ABYSS came off (0): whatever was saved, it starts off once */
    else if (!settings_load(&set, 140u) && set.ver == 27u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set.gbody = (uint8_t)((set.gbody + 4u) / 8u); }   /* before BODY was five bodies and nothing between */
    else if (!settings_load(&set, 140u) && set.ver == 26u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set.gbody = (uint8_t)((set.gbody + 4u) / 8u); set.gexc = set.gexc > 16u ? (uint8_t)(set.gexc - 16u) : 0; }   /* before EXCITE began at the rub */
    else if (!settings_load(&set, 135u) && set.ver == 25u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); }   /* before engine G */
    else if (!settings_load(&set, 135u) && set.ver == 24u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); }
    else if (!settings_load(&set, 132u) && set.ver == 23u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set.fsync = 0; set.fpwm = 0; set.fpwr = 4; }   /* before SYNC and PWM */
    else if (!settings_load(&set, 122u) && set.ver == 22u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); }   /* before engine F */
    else if (!settings_load(&set, 57u) && set.ver == 21u) { uint32_t k; set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set_slot_defaults(); for (k = 0; k < 8u; k++) set.eslots[0][k] = set.etune[k]; }   /* before the tunings' memories: the one there was is the first */
    else if (!settings_load(&set, 55u) && set.ver == 20u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set.edrive = 0; set.edist = 12; set_slot_defaults(); }   /* before LYR's DRIVE */
    else if (!settings_load(&set, 39u) && set.ver == 19u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set_e_defaults(); }   /* before engine E */
    else if (!settings_load(&set, 38u) && set.ver == 18u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set.doom = 0; set_e_defaults(); }   /* before DOOM on ALGORITHM */
    else if (!settings_load(&set, 36u) && set.ver == 17u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set.dbreath = set.dharm = set.dghost = 0; set.doom = 0; set_e_defaults(); }   /* before SWELL, HARMONY, GHOST */
    else if (!settings_load(&set, 31u) && set.ver == 16u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set_d_defaults(); set.doom = 0; set_e_defaults(); }   /* before engine D: all but its own */
    else if (!settings_load(&set, 26u) && set.ver == 15u) { set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_i_defaults(); set_h_defaults(); set.cmodel = 0; set.doom = (uint8_t)(set.doom * 2u); set.drift = 3; set.abyss = 0; set.btone = (uint8_t)(set.btone * 2u); set_g_defaults(); set_f_defaults(); set_c_defaults(); set_d_defaults(); set.doom = 0; set_e_defaults(); }   /* before engine C */
    else {                                      /* 0.5 kept the octave and the channel only */
        struct { uint8_t oct, ch; } old;
        uint8_t oct = 0, ch = 0;
        if (!settings_load(&old, sizeof old)) oct = old.oct, ch = old.ch;
        set.oct = oct; set.ch = ch; set.ver = SET_VER; set.lights = 4; set.bsub = 16; set_g_defaults(); set.sync_int = 0; set.tempo = 120; set.click = 0; set.link = 0;
        set_defaults();
    }
    set_check();
}
static void synth_apply(void)                   /* the settings to the sound */
{
    p_spread = set.spread; p_warp = set.warp; p_color = set.color; p_drift = set.drift; p_horn = set.horn; p_mass = set.mass;
    p_engine = set.eng; p_bsub = set.bsub; p_bbed = set.bbed; p_bair = set.bair; p_bmetal = set.bmetal; p_btone = set.btone; p_abyss = set.abyss; p_chor = set.dark; p_doom = set.doom;   /* (for all that sounds; LYR and NTRON have a DRIVE of their own besides, on ALGORITHM while they are on the screen) */
    p_cmodel = set.cmodel; p_cring = set.cring; p_cdust = set.cdust; p_cbright = set.cbright; p_csub = set.csub;
    p_dvowel = set.dvowel; p_dchoir = set.dchoir; p_dswell = set.dbreath; p_dharm = set.dharm; p_dghost = set.dghost; p_dmove = set.dmove; p_dthroat = set.dthroat;
    p_esharp = set.esharp; p_efm = set.efm; p_etime = set.etime; p_efb = set.efb; p_esrc = set.esrc; p_emix = set.emix; p_erate = set.erate; p_edepth = set.edepth; p_edrive = set.edrive; p_edist = set.edist;
    p_gbody = set.gbody; p_gexc = set.gexc; p_gpress = set.gpress; p_gdamp = set.gdamp; p_gscale = set.gscale;
    p_igr = set.igr; p_iden = set.iden; p_ispr = set.ispr; p_isca = set.isca; p_isrc = set.isrc; p_iscan = set.iscan; p_irev = set.irev; p_ishp = set.ishp; p_ilock = set.ilock;
    p_hch = set.hch; p_hpa = set.hpa; p_hbr = set.hbr; p_hmo = set.hmo; p_htim = set.htim; p_hdet = set.hdet; p_hstr = set.hstr; p_hgla = set.hgla; p_htide = set.htide;
    p_fshape = set.fshape; p_fdet = set.fdet; p_fcut = set.fcut; p_fres = set.fres; p_fmode = set.fmode; p_frate = set.frate; p_fdepth = set.fdepth; p_fnoise = set.fnoise; p_fint = set.fint; p_fdrive = set.fdrive; p_fsync = set.fsync; p_fpwm = set.fpwm; p_fpwr = set.fpwr;
    { uint32_t k; for (k = 0; k < NE; k++) p_etune[k] = (int32_t)set.etune[k] * 512 + (int8_t)set.oct * 49152; }
    att_step = TIME_STEP[set.att]; rel_step = TIME_STEP[set.rel];
}

/* ---- the screen: the name, the last note big, the keyboard with what sounds, the octave; or the GLOBAL page */
#define C_ACC RGB(229, 53, 43)                  /* red: what is being touched, what is on */
#define C_KEY RGB(242, 242, 240)
#define C_OFF RGB(138, 138, 134)                /* grey: labels */
#define C_TXT RGB(242, 242, 240)                /* white: values */
#define C_TRK RGB(58, 58, 56)                   /* dark grey: tracks, what is empty */
#define NO_NOTE 255u
#define KEY0 53u                                /* key 0 = F3 */
static int black(uint32_t note) { return (0x54Au >> (note % 12u)) & 1u; }

static char *put(char *p, const char *a) { while (*a) *p++ = *a++; *p = 0; return p; }
static char *put_u(char *p, uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    do { b[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static char *put_bpm(char *p, uint32_t bpm10)
{
    p = put_u(p, bpm10 / 10u);
    *p++ = '.';
    *p++ = (char)('0' + bpm10 % 10u);
    return put(p, " BPM");
}

static uint16_t g_stripe = RGB(229, 53, 43);    /* the stripe by the name: red, and breathing while this engine sounds */
/* LIGHTS: all the keys' and buttons' LEDs on faintly, so the panel can be read in the dark (GLOBAL page, PRESETS).
 * The pulse a frame in ns; 4000 is what a glowing LED gets (1/24 of a lit one) */
static const uint16_t LIGHT_NS[9] = {0, 250, 500, 750, 1000, 1500, 2000, 3000, 4000};
static uint16_t g_engs; static uint8_t g_full, g_saved;                  /* the engines that sound (bit e), and: a note just found no voice free */
static uint8_t g_touch = 255, g_hold, g_page, g_esel; /* (g_page: 2 = the MORE page) */           /* the knob turned last (KNOB 1..4: 0..3); HOLD and the octave, for the bar */
static int8_t g_oct;

static void cv_text_at(int32_t x, int32_t y, int32_t w, const felucca_font_t *f, const char *s, uint16_t c, int align)
{
    int32_t tw = text_w(f, s);
    cv_text(align == 1 ? x + (w - tw) / 2 : align == 2 ? x + w - tw : x, y, f, s, c);
}
/* a dial: a ring 3 pixels wide, open at the bottom (270 degrees, from lower left, clockwise), dark, and bright
 * as far as deg; soft edges (each pixel by how much of it the ring covers). In 1/16 pixel */
static void cv_dial(int32_t cx, int32_t cy, uint32_t deg, uint16_t c)
{
    const int32_t r = 20 * 16, w = 48;
    int32_t x, y, ex[2], ey[2];
    uint32_t k, ph[2];
    ph[0] = 405u * 11930465u; ph[1] = (135u + deg) * 11930465u;   /* where the track ends, where the value ends */
    for (k = 0; k < 2u; k++) { ex[k] = sine(ph[k] + 0x40000000u); ey[k] = sine(ph[k]); }
    for (y = (cy - r) / 16 - 3; y <= (cy + r) / 16 + 3; y++)
        for (x = (cx - r) / 16 - 3; x <= (cx + r) / 16 + 3; x++) {
            int32_t dx = x * 16 + 8 - cx, dy = y * 16 + 8 - cy, d = (int32_t)isqrt32((uint32_t)(dx * dx + dy * dy));
            int32_t ar = w / 2 + 8 - (d > r ? d - r : r - d), a0, av[2];
            uint32_t rr, gg, bb;
            if (ar <= 0) continue;
            if (ar > 16) ar = 16;
            a0 = 8 + (((-23170) * dy - 23170 * dx) >> 15);          /* past the start (lower left)? */
            a0 = a0 < 0 ? 0 : a0 > 16 ? 16 : a0;
            for (k = 0; k < 2u; k++) {
                int32_t a1 = 8 + ((dx * ey[k] - dy * ex[k]) >> 15);   /* before the end? */
                uint32_t span = k ? deg : 270u;
                a1 = a1 < 0 ? 0 : a1 > 16 ? 16 : a1;
                av[k] = !span ? 0 : span <= 180u ? (a0 < a1 ? a0 : a1) : (a0 > a1 ? a0 : a1);
                av[k] = (av[k] * ar) >> 4;
            }
            if (av[1] > av[0]) av[1] = av[0];
            rr = ((C_TRK >> 11) * (uint32_t)(av[0] - av[1]) + ((uint32_t)c >> 11) * (uint32_t)av[1]) >> 4;
            gg = (((C_TRK >> 5) & 63u) * (uint32_t)(av[0] - av[1]) + (((uint32_t)c >> 5) & 63u) * (uint32_t)av[1]) >> 4;
            bb = ((C_TRK & 31u) * (uint32_t)(av[0] - av[1]) + ((uint32_t)c & 31u) * (uint32_t)av[1]) >> 4;
            if (av[0]) cv_pset(x, y, (uint16_t)(rr << 11 | gg << 5 | bb));
        }
}

#define PG_A (g_page == 2u || g_page == 3u || g_page == 5u)   /* the second pages (MORE, ENV, LFO): four rows of bars, not dials */
static void draw_bar(void)                      /* the top: the engine, what it is set to, HOLD, the octave */
{
    char s[24], *p;
    const int32_t pa = PG_A;                    /* a second page: the name small, a rule under the two lines (the rows below need the room) */
    cv_begin(240, pa ? 44 : 52, C_BLACK);
    const char *nm = ENG_NAME[set.eng % NENG] + 2, *pg = g_page == 2u ? "MORE" : g_page == 5u ? "OSC" : g_page == 4u ? "TUNE" : g_page == 3u ? (set.eng == 8u ? "GRAINS" : set.eng == 7u ? "LAYERS" : set.eng == 5u ? "FILTER" : set.eng == 4u ? "DELAY" : "VOICES") : "";
    int32_t sx, sy, xe;
    char nb[12];
    { uint32_t j; for (j = 0; nm[j] && j < 11u; j++) nb[j] = nm[j] == 'O' ? '`' : nm[j] == 'Y' && set.eng == 4u ? '^' : nm[j]; nb[j] = 0; }   /* every O in an engine's name is the circled O, LYR's Y has its dots: glyphs of their own (tools/gen_font.py) */
    /* a red stripe, the name large beside it */
    if (pa) {
        cv_rect(12, 7, 6, 10, g_stripe);
        xe = cv_text(24, 4, &FONT_S, nb, C_TXT);
        cv_text(xe + 8, 4, &FONT_S, pg, C_ACC);
        cv_rect(12, 42, 216, 1, C_TRK);
    }
    else {
    cv_rect(12, 6, 4, 40, g_stripe);
    xe = cv_text(24, 2, &FONT_L, nb, C_TXT);
    cv_text(xe + 8, 9, &FONT_S, pg, C_ACC);
    }
    sx = 24; sy = pa ? 22 : 34;
    if (set.eng == 4u) {                        /* the voice touched last: where it is tuned, in semitones over C */
        char *q = put(s, "T");
        uint32_t j, mod = 0;
        for (j = 0; j < 8u; j++) mod |= set.etune[j] != set.eslots[set.eslot & 7u][j];
        *q++ = (char)('1' + (set.eslot & 7u)); *q++ = mod ? '*' : ' '; *q++ = ' ';
        q = put(q, "VOICE ");
        *q++ = (char)('1' + (g_esel & 7u)); *q++ = ' '; *q++ = ' ';
        static const char *const FR[8] = {"", ".125", ".25", ".375", ".5", ".625", ".75", ".875"};
        q = put_u(q, set.etune[g_esel & 7u] / 8u);
        q = put(q, FR[set.etune[g_esel & 7u] % 8u]);
        put(q, " ST");
    }
    else if (set.eng == 5u) {                   /* the wave, and where the second oscillator sits */
        static const char *const WV[5] = {"SINE", "TRI", "SAW", "SQUARE", "PULSE"}, *const IV[7] = {"-12", "-5", "+0", "+7", "+12", "+19", "+24"};
        char *q = put(s, WV[set.fshape / 8u]);
        if (set.fshape % 8u) { q = put(q, "-"); q = put(q, WV[set.fshape / 8u + 1u]); }
        q = put(q, "  "); put(q, IV[set.fint % 7u]);
    }
    else if (set.eng == 8u) { char *q = put(s, set.isrc ? "TONE" : "ENGINES"); if (!set.isrc && set.ilock) put(q, " LOCKED"); }   /* what the grains are cut from */
    else if (set.eng == 7u) {                   /* the layers that sound */
        char *q = s;
        if (set.hch) q = put(q, "CHOIR ");
        if (set.hpa) q = put(q, "PARTIALS ");
        if (set.hbr) q = put(q, "BREATH");
        *q = 0;
    }
    else if (set.eng == 6u) {                   /* the body, and what is done to it */
        char *q = put(s, BODY_NAME[set.gbody % NBODY]);
        q = put(q, "  "); q = put(q, EXC_NAME[set.gexc / 8u]);
        if (set.gexc % 8u) { q = put(q, "-"); put(q, EXC_NAME[set.gexc / 8u + 1u]); }
    }
    else if (set.eng == 3u) { char *q = put(s, "VOWEL "); q = put(q, VOWEL_NAME[set.dvowel / 8u]); if (set.dvowel % 8u) { q = put(q, "-"); put(q, VOWEL_NAME[set.dvowel / 8u + 1u]); } }
    else if (set.eng == 2u) put(s, MODEL_NAME[set.cmodel % NMODEL]);
    else if (set.eng == 1u) put(s, !set.btone ? "SINE" : set.btone <= 10u ? "BASS" : set.btone <= 20u ? "BASS  CELLI" : "BASS  CELLI  VIOLINS");   /* (B: who plays the bed, by BOW) */
    else put(s, SPREAD_NAME[set.spread % NSPREAD]);
    cv_text(sx, sy, &FONT_S, s, C_OFF);
    p = put(s, g_hold ? "" : "OCT ");            /* the octave: always up here (the line below is the engine's, all of it); */
    *p++ = g_oct < 0 ? '-' : '+';               /* with HOLD on, HOLD stands where OCT did, and the figure alone says it */
    *p++ = (char)('0' + (g_oct < 0 ? -g_oct : g_oct));
    *p = 0;
    cv_text_at(128, pa ? 4 : 9, 100, &FONT_S, s, C_OFF, 2);
    if (g_hold) cv_text_at(96, pa ? 4 : 9, 124 - text_w(&FONT_S, s), &FONT_S, "HOLD", C_ACC, 2);   /* (left of the figure, a space between) */
    if (g_saved) cv_text_at(128, pa ? 22 : 34, 100, &FONT_S, "SAVED", C_TXT, 2);   /* SAVE held: it is in the memory now */
    else if (g_full) cv_text_at(128, pa ? 22 : 34, 100, &FONT_S, "FULL", C_ACC, 2);   /* all four voices are held: the note did not sound */
    else if (g_engs & ~(1u << set.eng)) {       /* other engines sound under this one: their names, cut short (this one's stripe says its own) */
        int32_t x = 228, w, y = pa ? 22 : 34;
        uint32_t e, more = 0, j;
        for (e = NENG; e-- > 0u;) if ((g_engs >> e & 1u) && e != set.eng) {
            const char *en = ENG_NAME[e] + 2;
            for (j = 0; en[j] && j < 3u; j++) nb[j] = en[j] == 'O' ? '`' : en[j] == 'Y' && e == 4u ? '^' : en[j];   /* (its first three letters: SWA, RES, LYR) */
            nb[j] = 0;
            w = text_w(&FONT_S, nb);
            if (x - w < 120) { more++; continue; }   /* (no room: counted) */
            x -= w;
            cv_text(x, y, &FONT_S, nb, C_OFF);
            x -= 7;
        }
        if (more) { s[0] = '+'; s[1] = (char)('0' + more); s[2] = 0; cv_text(x - text_w(&FONT_S, s), y, &FONT_S, s, C_OFF); }
    }
    cv_blit(0, 0);
}

static char *put_time(char *p, uint32_t ms)     /* 300, 1.5S, 25S */
{
    if (ms < 1000u) return put_u(p, ms);
    p = put_u(p, ms / 1000u);
    if (ms % 1000u) { *p++ = '.'; *p++ = (char)('0' + ms % 1000u / 100u); }
    return put(p, "S");
}
static void draw_dials(void)                    /* KNOB 1..4, as they sit over the screen; on the MORE page: what they set there */
{
    static const char *const NAME[4][NENG][4] = {{{"SPREAD", "WARP", "COLOR", "HORN"}, {"BOW", "BED", "AIR", "METAL"}, {"MODEL", "RING", "DUST", "BRIGHT"}, {"VOWEL", "CHOIR", "SWELL", "MOVE"}, {"SHARP", "FM", "TIME", "FEEDBK"}, {"SHAPE", "DETUNE", "CUTOFF", "RESO"}, {"BODY", "EXCITE", "PRESS", "DAMP"}, {"CHOIR", "PARTIAL", "BREATH", "MOTION"}, {"GRAIN", "DENSITY", "SPRAY", "SCALE"}},
                                                 {{"MASS", "DRIFT", "ABYSS", "SIZE"}, {"SUB", "DRIFT", "ABYSS", "SIZE"}, {"SUB", "DRIFT", "ABYSS", "SIZE"}, {"THROAT", "DRIFT", "ABYSS", "SIZE"}, {"SOURCE", "DRIFT", "ABYSS", "SIZE"}, {"OSC 2", "DRIFT", "ABYSS", "SIZE"}, {"SCALE", "DRIFT", "ABYSS", "SIZE"}, {"TIMBRE", "DRIFT", "ABYSS", "SIZE"}, {"SOURCE", "DRIFT", "ABYSS", "SIZE"}},
                                                 {{"", "", "", ""}, {"", "", "", ""}, {"", "", "", ""}, {"HARMONY", "GHOST", "", ""}, {"MIX", "RATE", "DEPTH", "DIST"}, {"MODE", "PULSE", "DEPTH", "NOISE"}, {"", "", "", ""}, {"DETUNE", "STRETCH", "GLASS", "TIDE"}, {"SCAN", "REVERSE", "SHAPE", "LOCK"}},
                                                 {{"", "", "", ""}, {"", "", "", ""}, {"", "", "", ""}, {"", "", "", ""}, {"", "", "", ""}, {"SYNC", "PWM", "SPEED", ""}, {"", "", "", ""}, {"", "", "", ""}, {"", "", "", ""}}};
    uint32_t val[4] = {0, 0, 0, 0}, max[4] = {16, 16, 16, 16}, k, more = g_page == 2u, pg = g_page == 5u ? 3u : g_page == 3u ? 2u : more;
    char s[12];
    if (g_page == 4u) {                         /* TUNE: eight voices, each as high as it is tuned; lit: it sounds */
        cv_begin(240, 54, C_BLACK);
        for (k = 0; k < NE; k++) {
            int32_t x = 20 + 27 * (int32_t)k, h = 2 + (int32_t)set.etune[k] * 46 / 255;
            cv_rect(x, 4, 12, 48, C_TRK);
            cv_rect(x, 52 - h, 12, h, k == (g_esel & 7u) ? C_ACC : (e_gate >> k & 1u) ? C_TXT : C_OFF);
        }
        cv_blit(0, 58);
        cv_begin(240, 20, C_BLACK);
        for (k = 0; k < NE; k++) { s[0] = (char)('1' + k); s[1] = 0; cv_text_at(12 + 27 * (int32_t)k, 2, 28, &FONT_S, s, k == (g_esel & 7u) ? C_ACC : C_OFF, 1); }
        cv_blit(0, 114);
        return;
    }
    if (pg == 3u) { val[0] = set.fsync; val[1] = set.fpwm; val[2] = set.fpwr; }
    else if (pg == 2u) { if (set.eng == 8u) { val[0] = set.iscan; val[1] = set.irev; val[2] = set.ishp; val[3] = set.ilock; max[3] = 1; } else if (set.eng == 7u) { val[0] = set.hdet; val[1] = set.hstr; val[2] = set.hgla; val[3] = set.htide; } else if (set.eng == 5u) { val[0] = set.fmode; val[1] = set.frate; val[2] = set.fdepth; val[3] = set.fnoise; } else if (set.eng == 4u) { val[0] = set.emix; val[1] = set.erate; val[2] = set.edepth; val[3] = set.edist; } else { val[0] = set.dharm; val[1] = set.dghost; } }
    else if (more) {
        if (set.eng == 8u) { val[0] = set.isrc; max[0] = 1; } else if (set.eng == 7u) { val[0] = set.htim; max[0] = 16; } else if (set.eng == 6u) { val[0] = set.gscale; max[0] = 16; } else if (set.eng == 5u) { val[0] = set.fint; max[0] = 6; } else if (set.eng == 4u) { val[0] = set.esrc; max[0] = 16; } else if (set.eng == 3u) { val[0] = set.dthroat; max[0] = 16; } else if (set.eng == 2u) { val[0] = set.csub; max[0] = 16; } else if (set.eng == 1u) { val[0] = set.bsub; max[0] = 16; } else { val[0] = set.mass; max[0] = 16; }
        val[1] = set.drift; max[1] = 16; val[2] = set.abyss; max[2] = 16; val[3] = set.size + 1u; max[3] = FX_NSIZE;
    }
    else if (set.eng == 8u) { val[0] = set.igr; val[1] = set.iden; val[2] = set.ispr; val[3] = set.isca; }
    else if (set.eng == 7u) { val[0] = set.hch; val[1] = set.hpa; val[2] = set.hbr; val[3] = set.hmo; }
    else if (set.eng == 6u) { val[0] = set.gbody + 1u; max[0] = NBODY; val[1] = set.gexc; max[1] = 16; val[2] = set.gpress; val[3] = set.gdamp; }
    else if (set.eng == 5u) { val[0] = set.fshape; max[0] = 32; val[1] = set.fdet; val[2] = set.fcut; max[2] = 32; val[3] = set.fres; }
    else if (set.eng == 4u) { val[0] = set.esharp; val[1] = set.efm; val[2] = set.etime; val[3] = set.efb; }
    else if (set.eng == 3u) { val[0] = set.dvowel; max[0] = 32; val[1] = set.dchoir; max[1] = 16; val[2] = set.dbreath; max[2] = 16; val[3] = set.dmove; max[3] = 16; }
    else if (set.eng == 2u) { val[0] = set.cmodel; max[0] = NMODEL - 1u; val[1] = set.cring; max[1] = 32; val[2] = set.cdust; max[2] = 16; val[3] = set.cbright; max[3] = 16; }
    else if (set.eng == 1u) { val[0] = set.btone; max[0] = 32; val[1] = set.bbed; max[1] = 16; val[2] = set.bair; max[2] = 32; val[3] = set.bmetal; max[3] = 16; }
    else { val[0] = set.spread; max[0] = NSPREAD - 1u; val[1] = set.warp; max[1] = NWARP - 1u; val[2] = set.color; max[2] = NCOLOR - 1u; val[3] = set.horn; max[3] = 16; }
    if (PG_A) {                                 /* a second page: a row a knob: its name, a bar, the value */
        for (k = 0; k < 4u; k++) {
            int32_t w = (int32_t)(val[k] * 128u / max[k]);
            uint16_t c = !val[k] ? C_OFF : g_touch == (k | 128u) ? C_ACC : C_TXT;
            cv_begin(240, 30, C_BLACK);
            if (NAME[pg][set.eng % NENG][k][0]) {
                cv_text(12, 7, &FONT_S, NAME[pg][set.eng % NENG][k], C_OFF);
                cv_rect(72, 9, 128, 12, C_TRK);
                cv_rect(72, 9, w, 12, C_TXT);
                cv_rect(72 + (w > 1 ? w - 2 : 0), 6, 2, 18, val[k] ? C_ACC : C_OFF);
                put_u(s, val[k]);
                cv_text_at(204, 7, 24, &FONT_S, s, c, 2);   /* (the figure small: the bar says how much, the figure which step) */
            }
            cv_blit(0, 44 + 30 * (int32_t)k);
        }
        return;
    }
    cv_begin(240, 54, C_BLACK);                 /* (two strips: a canvas holds 64 rows) */
    for (k = 0; k < 4u; k++) {
        int32_t cx = 36 + 56 * (int32_t)k;
        uint16_t c = g_touch == (k | (pg ? 128u : 0u)) ? C_ACC : C_TXT;
        if (!NAME[pg][set.eng % NENG][k][0]) continue;
        cv_dial(cx * 16, 28 * 16, val[k] * 270u / max[k], c);
        put_u(s, val[k]);
        cv_text_at(cx - 28, 28 - (int32_t)FONT_M.h / 2, 56, &FONT_M, s, c, 1);
    }
    cv_blit(0, 58);
    cv_begin(240, 20, C_BLACK);
    for (k = 0; k < 4u; k++) cv_text_at(8 + 56 * (int32_t)k, 2, 56, &FONT_S, NAME[pg][set.eng % NENG][k], C_OFF, 1);
    cv_blit(0, 114);
}

static void draw_params(void) { draw_bar(); draw_dials(); }

static void draw_head(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_params();
}

static uint32_t g_fxheld;                      /* FX held down: ALGORITHM is CHORALE */
static void draw_fx(uint32_t freeze)            /* SELECT and ALGORITHM, as bars; FX: the tail frozen (red) */
{
    char s[16], *p = s;
    cv_begin(240, 44, C_BLACK);
    if (PG_A) {                                 /* a second page: the two side by side under a rule, thin bars */
        uint32_t v = g_fxheld ? set.dark : set.eng == 5u ? set.fdrive : set.eng == 4u ? set.edrive : set.doom, more = g_page == 2u;
        cv_rect(12, 2, 216, 1, C_TRK);
        cv_text(12, 8, &FONT_S, more ? "ATTACK" : freeze ? "FREEZE" : "SPACE", !more && freeze ? C_ACC : C_OFF);
        if (more) put_time(s, TIME_MS[set.att % NTIME]);
        else if (!set.space) put(s, "OFF");
        else if (FX_T60_DS[set.space] == 65535u) put(s, "INF");
        else if (FX_T60_DS[set.space] >= 1200u) { p = put_u(p, FX_T60_DS[set.space] / 600u); put(p, "M"); }
        else { p = put_u(p, FX_T60_DS[set.space] / 10u); put(p, "S"); }
        cv_text_at(12, 8, 104, &FONT_S, s, C_TXT, 2);
        cv_rect(12, 28, 104, 4, C_TRK);
        cv_rect(12, 28, (int32_t)(more ? set.att * 104u / (NTIME - 1u) : set.space * 104u / (FX_NSPACE - 1u)), 4, !more && freeze ? C_ACC : C_TXT);
        cv_text(124, 8, &FONT_S, more ? "RELEASE" : g_fxheld ? "CHORALE" : set.eng == 4u || set.eng == 5u ? "DRIVE" : "DOOM", !more && g_fxheld ? C_ACC : C_OFF);
        if (more) put_time(s, TIME_MS[set.rel % NTIME]); else if (v) put_u(s, v); else put(s, "OFF");
        cv_text_at(124, 8, 104, &FONT_S, s, more || v ? C_TXT : C_OFF, 2);
        cv_rect(124, 28, 104, 4, C_TRK);
        cv_rect(124, 28, (int32_t)(more ? set.rel * 104u / (NTIME - 1u) : v * 104u / (g_fxheld || set.eng == 4u || set.eng == 5u ? 16u : 32u)), 4, C_TXT);
        cv_blit(0, 166);
        return;
    }
    if (g_page == 2u) {                         /* MORE: SELECT is ATTACK, ALGORITHM is RELEASE */
        cv_text(12, 2, &FONT_S, "ATTACK", C_OFF);
        cv_rect(82, 6, 98, 8, C_TRK);
        cv_rect(82, 6, (int32_t)(set.att * 98u / (NTIME - 1u)), 8, C_TXT);
        put_time(s, TIME_MS[set.att % NTIME]);
        cv_text_at(184, 2, 44, &FONT_S, s, C_TXT, 2);
        cv_text(12, 22, &FONT_S, "RELEASE", C_OFF);
        cv_rect(82, 26, 98, 8, C_TRK);
        cv_rect(82, 26, (int32_t)(set.rel * 98u / (NTIME - 1u)), 8, C_TXT);
        put_time(s, TIME_MS[set.rel % NTIME]);
        cv_text_at(184, 22, 44, &FONT_S, s, C_TXT, 2);
        cv_blit(0, 156);
        return;
    }
    cv_text(12, 2, &FONT_S, freeze ? "FREEZE" : "SPACE", freeze ? C_ACC : C_OFF);
    cv_rect(70, 6, 110, 8, C_TRK);
    cv_rect(70, 6, (int32_t)(set.space * 110u / (FX_NSPACE - 1u)), 8, freeze ? C_ACC : C_TXT);
    if (!set.space) put(s, "OFF");
    else if (FX_T60_DS[set.space] == 65535u) put(s, "INF");
    else if (FX_T60_DS[set.space] >= 1200u) { p = put_u(p, FX_T60_DS[set.space] / 600u); put(p, "M"); }
    else { p = put_u(p, FX_T60_DS[set.space] / 10u); put(p, "S"); }
    cv_text_at(184, 2, 44, &FONT_S, s, C_TXT, 2);
    {
        uint32_t v = g_fxheld ? set.dark : set.eng == 5u ? set.fdrive : set.eng == 4u ? set.edrive : set.doom;
        cv_text(12, 22, &FONT_S, g_fxheld ? "CHORALE" : set.eng == 4u || set.eng == 5u ? "DRIVE" : "DOOM", g_fxheld ? C_ACC : C_OFF);
        cv_rect(70, 26, 110, 8, C_TRK);
        cv_rect(70, 26, (int32_t)(v * 110u / (g_fxheld || set.eng == 4u || set.eng == 5u ? 16u : 32u)), 8, C_TXT);   /* (DOOM: 32 steps; CHORALE and the DRIVEs: 16) */
        if (v) put_u(s, v); else put(s, "OFF");
    }
    cv_text_at(184, 22, 44, &FONT_S, s, C_TXT, 2);
    cv_blit(0, 156);
}

static void draw_keys(uint32_t lit, uint32_t oth, uint32_t edge)   /* the 27 keys in a row, the black ones short. lit: this engine's notes
                                                 * (red); oth: other engines' (white); edge: this engine sounds below (1) or above (2) these keys */
{
    uint32_t k;
    int32_t j;
    cv_begin(240, 18, C_BLACK);
    for (k = 0; k < 27u; k++)
        cv_rect(12 + (int32_t)k * 8, 0, 7, black(KEY0 + k) ? 10 : 16, lit >> k & 1u ? C_ACC : oth >> k & 1u ? C_TXT : black(KEY0 + k) ? C_TRK : C_OFF);
    for (j = 0; j < 5; j++) {                   /* an arrow at the side: it sounds over there */
        if (edge & 1u) cv_rect(3 + j, 8 - j, 1, 1 + 2 * j, C_ACC);
        if (edge & 2u) cv_rect(236 - j, 8 - j, 1, 1 + 2 * j, C_ACC);
    }
    cv_blit(0, 210);
}

static void draw_status(int32_t oct, uint32_t ch, uint32_t hold)
{
    (void)ch;
    g_oct = (int8_t)oct; g_hold = (uint8_t)hold;
    draw_bar();
}

__attribute__((unused)) static void draw_midi(uint32_t src, uint32_t bpm10, uint32_t ext, uint32_t run)   /* where notes came from, the tempo */
{
    char s[40], *p = s;
    *p = 0;
    if (src) p = put(p, src == 2u ? "TRS IN  " : "USB IN  ");
    p = put(p, ext ? "SYNC " : run ? "PLAY " : "");
    put_bpm(p, ext ? (bpm10 + 5u) / 10u * 10u : bpm10);   /* (a master's tempo is measured to ~0.3 %: whole BPM) */
    draw_text_box(0, 120, 240, &FONT_S, s, run ? C_TXT : C_OFF, 1);
}

static void draw_load(void)                     /* LOAD: the sound's share of the processor, the mean and the worst block since last time */
{
    char s[40], *p;
    uint32_t a = (ld_avg + 128u) >> 8, k = (ld_pk + 128u) >> 8;
    ld_pk = 0;
    p = put(s, "LOAD "); p = put_u(p, a); p = put(p, " %  PEAK "); p = put_u(p, k); p = put(p, " %");
    if (g_eco) { p = put(p, "  ECO "); put_u(p, g_eco); }   /* (the guard is at it: its step) */
    draw_text_box(0, 182, 240, &FONT_S, s, k >= 95u ? C_ACC : C_OFF, 1);
}
static void draw_global(void)                   /* the GLOBAL page, all of it */
{
    char s[40], *p;
    lcd_fill(0, 54, 240, 186, C_BLACK);
    draw_text_box(0, 60, 240, &FONT_S, "GLOBAL", C_ACC, 1);
    p = put(s, "K1 MIDI CH   ");
    if (set.ch) put_u(p, set.ch); else put(p, "OMNI");
    draw_text_box(0, 80, 240, &FONT_S, s, C_TXT, 1);
    draw_text_box(0, 97, 240, &FONT_S, set.sync_int ? "K2 SYNC  INTERNAL" : "K2 SYNC  AUTO", C_TXT, 1);
    p = put(s, "K3 TEMPO  ");
    put_u(p, set.tempo);
    draw_text_box(0, 114, 240, &FONT_S, s, C_TXT, 1);
    draw_text_box(0, 131, 240, &FONT_S, set.click ? "K4 CLICK  ON" : "K4 CLICK  OFF", C_TXT, 1);
#if !BOARD_SMK37
    p = put(s, "SEL VIBE LINK  ");
    put(p, LINK_NAME[link_mode % 3u]);
    draw_text_box(0, 148, 240, &FONT_S, s, C_TXT, 1);
#endif
    p = put(s, "PRESETS LIGHTS  ");
    if (set.lights) put_u(p, set.lights); else put(p, "OFF");
    draw_text_box(0, 165, 240, &FONT_S, s, C_TXT, 1);
    draw_load();
#ifdef SLOT_N                                   /* (which of the firmwares in the flash this is: no first screen says it after a warm hand-over) */
    draw_text_box(0, 202, 240, &FONT_S, "THIS IS  V " APP_VER, C_ACC, 1);
#else
    draw_text_box(0, 202, 240, &FONT_S, "REC = TAP   GLO = BACK", C_OFF, 1);
#endif
    draw_text_box(0, 220, 240, &FONT_S, "DR`NE", C_ACC, 1);   /* the firmware's name (` is the circled O) */
}

/* ---- the start-up screen: 3.2 seconds, or till a key, a button or a knob (which does what it does anyway; the sound
 * runs from the first moment). The red ring draws itself from the top, clockwise (0.5 s), the small O comes into it,
 * DR and NE come in from left and right (to 1.1 s), then DARK AMBIENT (to 1.4 s). A pause; at 1.9 s the version and who
 * made it (to 2.2 s); and it stands till 3.2 s */
#define APP_VERSION "V " APP_VER              /* (the release's, tools/build.py) */
#define SPLASH_MS 3200u
static uint16_t col_fade(uint16_t c, int32_t a)   /* a colour at a / 16 of itself */
{
    a = a < 0 ? 0 : a > 16 ? 16 : a;
    return (uint16_t)((((uint32_t)(c >> 11) * (uint32_t)a >> 4) << 11) | ((((uint32_t)(c >> 5) & 63u) * (uint32_t)a >> 4) << 5) | (((uint32_t)c & 31u) * (uint32_t)a >> 4));
}
/* a ring from the top, clockwise, as far as deg (360: all of it); soft edges. cx, cy, r (its middle), w in 1/16 pixel */
static void cv_arc(int32_t cx, int32_t cy, int32_t r, int32_t w, uint32_t deg, uint16_t c)
{
    int32_t x, y, ec = sine(deg * 11930465u + 0x40000000u), es = sine(deg * 11930465u);
    if (!deg) return;
    for (y = (cy - r - w) / 16 - 1; y <= (cy + r + w) / 16 + 1; y++)
        for (x = (cx - r - w) / 16 - 1; x <= (cx + r + w) / 16 + 1; x++) {
            int32_t dx = x * 16 + 8 - cx, dy = y * 16 + 8 - cy, d = (int32_t)isqrt32((uint32_t)(dx * dx + dy * dy));
            int32_t ar = w / 2 + 8 - (d > r ? d - r : r - d), a0, a1, a;
            if (ar <= 0) continue;
            if (ar > 16) ar = 16;
            if (deg >= 360u) a = 16;
            else {
                a0 = 8 + dx; a0 = a0 < 0 ? 0 : a0 > 16 ? 16 : a0;                       /* past the top? */
                a1 = 8 - ((dx * ec + dy * es) >> 15); a1 = a1 < 0 ? 0 : a1 > 16 ? 16 : a1;   /* before the end? */
                a = deg <= 180u ? (a0 < a1 ? a0 : a1) : (a0 > a1 ? a0 : a1);
            }
            a = (a * ar) >> 4;
            if (a) cv_pset(x, y, col_fade(c, a));
        }
}
static int32_t splash_ease(uint32_t t, uint32_t t0, uint32_t t1)   /* 0 .. 256 between t0 and t1, slowing to the end */
{
    int32_t u;
    if (t <= t0) return 0;
    if (t >= t1) return 256;
    u = 256 - (int32_t)((t - t0) * 256u / (t1 - t0));
    return 256 - ((u * u) >> 8);
}
#ifdef SLOT_N
static uint32_t home_arm;                       /* HOME was seen up since this firmware woke */
static uint32_t home_go;                        /* another firmware was asked for (1 + its slot): the way out closes first */
#define SLOT_DUCK home_go
/* The list of the firmwares in the flash: HOME held half a second shows it, PRESETS moves through it while HOME stays
 * down, letting HOME go wakes the one chosen (the one that runs: nothing happens). The sound goes on meanwhile. */
static uint32_t pick, pick_sel, pick_drawn, pick_close;
static const char *const SLOT_NAME[SLOT_COUNT] = {SLOT_NAMES};
static void pick_draw(void)
{
    uint32_t i;
    if (pick_drawn == ~0u) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        draw_text_box(0, 14, 240, &FONT_S, "SYNTH", C_ACC, 1);
        draw_text_box(0, 214, 240, &FONT_S, "TURN PRESETS   LET GO", C_OFF, 1);
    }
    for (i = 0; i < SLOT_COUNT; i++) {
        uint32_t y = 50u + i * 38u, on = i == pick_sel;
        lcd_fill(0, y, 240, 36, C_BLACK);
        if (on) lcd_fill(14, y + 3u, 5, 26, C_ACC);
        draw_text_box(30, y, 140, &FONT_M, slot_there(i) ? SLOT_NAME[i] : "-", on ? C_TXT : C_OFF, 0);
        if (i == SLOT_N) draw_text_box(170, y + 8u, 56, &FONT_S, "NOW", C_OFF, 2);
    }
    pick_drawn = pick_sel;
}
#else
#define SLOT_DUCK 0u
#endif
static void splash_draw(uint32_t t)             /* t: milliseconds since it began */
{
    static uint32_t drawn_name = ~0u, drawn_sub = ~0u, drawn_meta = ~0u;
    const int32_t dia = FONT_XL_CAP, gap = 4;
    int32_t wl = text_w(&FONT_XL, "DR"), wr = text_w(&FONT_XL, "NE") - 2, x0 = (240 - (wl + gap + dia + gap + 2 + wr)) / 2;
    int32_t in = splash_ease(t, 650, 1100), off = (14 * (256 - in)) >> 8, a;
    uint32_t deg = t >= 500u ? 360u : t * 360u / 500u, key;
    if (!t) { drawn_name = drawn_sub = drawn_meta = ~0u; lcd_fill(0, 0, 240, 240, C_BLACK); }
    key = deg | (uint32_t)in << 10 | (uint32_t)splash_ease(t, 450, 650) << 20;
    if (key != drawn_name) {                    /* the name: only while something in it moves */
        drawn_name = key;
        cv_begin(240, FONT_XL.h, C_BLACK);
        cv_arc((x0 + wl + gap) * 16 + dia * 8, FONT_XL_TOP * 16 + dia * 8, dia * 8 - 40, 80, deg, C_ACC);
        if (t > 450u) cv_text(x0 + wl + gap, 0, &FONT_XL, "O", col_fade(C_ACC, splash_ease(t, 450, 650) >> 4));
        if (in) {
            cv_text(x0 - off, 0, &FONT_XL, "DR", col_fade(C_ACC, in >> 4));
            cv_text(x0 + wl + gap + dia + gap + 2 + off, 0, &FONT_XL, "NE", col_fade(C_ACC, in >> 4));
        }
        cv_blit(0, 84);
    }
    a = splash_ease(t, 1100, 1400) >> 4;
    if (a && (uint32_t)a != drawn_sub) {        /* DARK AMBIENT, its letters apart */
        static const char SUB[] = "DARK AMBIENT";
        char one[2] = {0, 0};
        int32_t w = 0, x;
        uint32_t i;
        drawn_sub = (uint32_t)a;
        for (i = 0; SUB[i]; i++) { one[0] = SUB[i]; w += text_w(&FONT_S, one) + 4; }
        cv_begin(240, FONT_S.h, C_BLACK);
        for (i = 0, x = (240 - (w - 4)) / 2; SUB[i]; i++) { one[0] = SUB[i]; x = cv_text(x, 0, &FONT_S, one, col_fade(C_OFF, a)) + 4; }
        cv_blit(0, 140);
    }
    a = splash_ease(t, 1900, 2200) >> 4;
    if (a && (uint32_t)a != drawn_meta) {       /* the version (where the octave will be), and who made it */
        int32_t x;
        drawn_meta = (uint32_t)a;
        draw_text_box(164, 9, 64, &FONT_S, APP_VERSION, col_fade(C_OFF, a), 2);
        cv_begin(240, FONT_S.h, C_BLACK);
        x = (240 - text_w(&FONT_S, "CREATED BY PHRAGMENTS")) / 2;
        x = cv_text(x, 0, &FONT_S, "CREATED BY ", col_fade(C_OFF, a));
        cv_text(x, 0, &FONT_S, "PHRAGMENTS", col_fade(C_TXT, a));
        cv_blit(0, 214);
    }
}

/* ---- MIDI in: from the main loop, and from app_idle while the screen draws (idle_ok) */
static uint32_t idle_ok;
static void app_idle(void)
{
    if (idle_ok) midi_poll(1);
}

#ifdef DRONE_PLUGIN
static volatile uint32_t plug_dirty;
#endif
static void app_main(void)
{
    uint32_t prev = 0, k, t_change = 0, dirty = 0, lit_drawn = ~0u, oth_drawn = 0, status_drawn = ~0u;
    uint32_t midi_drawn = ~0u, page = 0, page_drawn = ~0u;   /* page: 0 the keyboard, 1 GLOBAL */
    uint8_t held[27] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};   /* the note each key plays (NO_NOTE, as now with HOLD on: none to stop when it is let go) */
    uint32_t load_t = 0;
    uint32_t full_seen = 0, full_t = 0, full_on = 0, sv_req = 0, save_t = 0, saved_on = 0, saved_t = 0;
#ifdef DRONE_PLUGIN
    uint32_t splash = 0, splash_t0 = 0;         /* (the plugin opens on its screen) */
#else
    uint32_t splash = 1, splash_t0 = fm1_ms;
#endif
    uint32_t hold = 1, hold_t = 0, hold_down = 0, drop = 0, freeze = 0, fx_used = 0, fx_drawn = ~0u, fx_drawn2 = ~0u, tune_drawn = ~0u, save_down = 0, save_used = 0;   /* HOLD (ARP; on when it wakes: a key starts a note that stays, ARP makes the keys play only while down): the keys switch notes on and off; held long = all off */
#if BOARD_SMK37
    static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};   /* white key -> key */
    uint8_t pad_note[16] = {0}, ext_note[FM1_NKEY] = {0};
    smk_pw_t wheel = {0};
    smk_pad_events = 1;                         /* the pads as events (smk_pad_take): they play here, lit while they sound */
#endif
    set_load();
    set.oct = (uint8_t)-1;                      /* it always wakes an octave down, whatever it was left at */
    midi_ch = set.ch;
    clk_tempo = set.tempo;
    clock_set_sync(set.sync_int);
    click_on = set.click;
    link_set(set.link);
    synth_apply();
    fx_set(set.space, 0, 0, set.size);
    fm1_led_backlight(LIGHT_NS[set.lights > 8u ? 4u : set.lights]);

    if (splash) splash_draw(0); else draw_head();

    for (;;) {
        uint32_t keys, down, up, rel, b, lit = 0, oth = 0, edge = 0, st;
        int32_t oct = (int8_t)set.oct, e;
        uint32_t base = (uint32_t)((int32_t)KEY0 + 12 * (set.eng == 4u ? 0 : oct));   /* (LYRA: the keys are sensors, whatever the octave) */
        if (mirror_poll()) {                    /* FM-1 Mirror opened (or rows were lost): everything drawn again */
            draw_head();
            lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = ~0u;
        }
        if (backup_poll()) { platform_poll(); continue; }   /* a restore from the backup page: nothing else runs */
        platform_poll();
        clock_poll();
#ifdef DRONE_PLUGIN
        if (plug_dirty) {                       /* the plugin's host set something (a parameter, a saved state): all of it again */
            plug_dirty = 0;
            midi_ch = set.ch; clk_tempo = set.tempo; click_on = set.click;
            synth_apply(); fx_set(set.space, 0, freeze, set.size);
            fm1_led_backlight(LIGHT_NS[set.lights > 8u ? 4u : set.lights]);
            lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = tune_drawn = ~0u;
        }
#endif

        if (link_mode == 2u) {                  /* VIBE LINK CONTROL: the panel is the VIBE's */
            int32_t o = oct;
            if (link_control(&o)) { draw_head(); lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = ~0u; prev = fm1_in.notes; }
            if (o != oct) { set.oct = (uint8_t)o; dirty = 1; t_change = fm1_ms; }
            set.link = link_mode;
            midi_poll(0);                       /* (MIDI in still plays nothing here: the voices were stopped) */
            all_off();
            continue;
        }

        keys = fm1_in.notes;                    /* bit k: key k (0 = F3 .. 26 = G5) */
        down = keys & ~prev;
        up = prev & ~keys;
        prev = keys;
        for (k = 0; k < 27u; k++) {             /* (a key stops the note it started: the octave may change meanwhile) */
#if BOARD_SMK37
            uint32_t vel = fm1_in.key_vel[SMK_KEY_F3 + k];   /* the SMK's keys feel the velocity */
#else
            uint32_t vel = 100;
#endif
            if (down >> k & 1u) {
                uint32_t note = base + k;
                held[k] = NO_NOTE;
                if (save_down && set.eng == 4u && e_sensor(note) < NE) {   /* SAVE and a white key: the tuning into that memory */
                    uint32_t j, m = e_sensor(note);
                    for (j = 0; j < 8u; j++) set.eslots[m][j] = set.etune[j];
                    set.eslot = (uint8_t)m; save_used = 1; dirty = 1; t_change = fm1_ms; status_drawn = tune_drawn = ~0u;
                    continue;
                }
                if (set.eng == 4u && e_sensor(note) < NE) g_esel = (uint8_t)e_sensor(note);   /* (TUNE: the voice touched last) */
                if (hold) key_note(!sounding(note), note, vel);          /* HOLD: on, and it stays; again, off */
                else { held[k] = (uint8_t)note; key_note(1, note, vel); }
            }
            if (up >> k & 1u && held[k] != NO_NOTE) key_note(0, held[k], 0);
        }
#if BOARD_SMK37
        while ((e = smk_extkey_take()) >= 0) {  /* the keys left and right of the FM-1's 27: key << 8 | velocity */
            uint32_t key = (uint32_t)e >> 8, vel = (uint32_t)e & 0x7Fu;
            if (key >= FM1_NKEY) continue;
            if (vel) { ext_note[key] = (uint8_t)(base + key - SMK_KEY_F3); key_note(1, ext_note[key], vel); }
            else if (ext_note[key]) { key_note(0, ext_note[key], 0); ext_note[key] = 0; }
        }
        while ((e = smk_pad_take()) >= 0) {     /* a pad: hardware pad << 8 | velocity (0 = let go) */
            uint32_t pad = ((uint32_t)e >> 8) & 15u, vel = (uint32_t)e & 0x7Fu;
            uint32_t w = pad < 8u ? pad + 8u : pad - 8u;   /* bottom row = white keys 1-8, top row 9-16 */
            if (vel) { pad_note[pad] = (uint8_t)(base + WHITE[w]); key_note(1, pad_note[pad], vel); }
            else if (pad_note[pad]) { key_note(0, pad_note[pad], 0); pad_note[pad] = 0; }
        }
        wheel_q12 = smk_pw_bend(&wheel, fm1_in.wheel[0], fm1_ms);   /* 1/4096 semitone */
#endif

        b = fm1_input_edges(&rel);              /* buttons pressed since the last call (bit = button id) */
#ifdef SLOT_N                                   /* HOME still down from the firmware before is not a press: it counts once it was let go */
        if (home_arm < 3u) {                    /* (0 the first pass, 1 the first 400 ms, 2 it came down with us: till it is up, 3 ours) */
            if (b & (1u << BTN_HOME)) home_arm = 2;
            else if (home_arm == 2u) { if (rel & (1u << BTN_HOME)) home_arm = 3; }
            else if (home_arm == 1u && fm1_ms - splash_t0 > 400u) home_arm = 3;
            else if (home_arm == 0u) { home_arm = 1; slot_remember(SLOT_N); }   /* (woken by another: this one is the last now) */
            b &= ~(1u << BTN_HOME); rel &= ~(1u << BTN_HOME);
        }
#endif
        link_buttons(b, rel);                   /* (VIBE LINK ON: they go out as well) */
        link_master();
        if (b & (1u << BTN_OCT_DOWN) && oct > -3) { set.oct = (uint8_t)(oct - 1); dirty = 1; t_change = fm1_ms; }
        if (b & (1u << BTN_OCT_UP) && oct < 3) { set.oct = (uint8_t)(oct + 1); dirty = 1; t_change = fm1_ms; }
        if (b & (1u << BTN_ARP)) { hold_down = 1; hold_t = fm1_ms; }
        if (hold_down == 1u && fm1_ms - hold_t > 600u) { drop = 1; hold_down = 2; }   /* held: every note ends, HOLD stays on */
        if (rel & (1u << BTN_ARP)) {            /* tapped: HOLD on / off; off lets the drone go */
            if (hold_down == 1u) {
                hold ^= 1u; drop = !hold;
                if (hold) { uint32_t j; for (j = 0; j < 27u; j++) held[j] = NO_NOTE; }   /* on: what the keys hold now stays when they are let go */
            }
            hold_down = 0;
        }
        if (drop) {                             /* the held notes end (with the release), except under a key still down */
            for (k = 0; k < NV; k++) {
                uint32_t j, keep = 0;
                for (j = 0; j < 27u; j++) keep |= held[j] == voice[k].note;
                if (voice[k].gate && !keep) { key_note(0, voice[k].note, 0); voice[k].gate = 0; }   /* (whichever engine it is in, whatever the keys are now) */
            }
            for (k = 0; k < NE; k++) {          /* (LYRA's sensors) */
                uint32_t j, keep = 0;
                for (j = 0; j < 27u; j++) keep |= held[j] != NO_NOTE && e_sensor(held[j]) == k;
                if ((e_gate >> k & 1u) && !keep) e_gate &= ~(1u << k);
            }
            drop = 0;
        }
        if (b & (1u << BTN_SAVE)) { save_down = 1; save_used = 0; save_t = fm1_ms; }
        if (save_down && !save_used && fm1_ms - save_t > 500u) { sv_req = 1; save_used = 2; }   /* held: everything is saved (below) */
        if ((rel & (1u << BTN_SAVE)) && save_down && save_used == 1u) sv_req = 1;   /* (LYR: a tuning put into a memory is saved with it) */
        if (rel & (1u << BTN_SAVE)) {           /* LYR: SAVE tapped: the next of the eight tunings */
            if (save_down && !save_used && set.eng == 4u) {
                uint32_t j;
                set.eslot = (uint8_t)((set.eslot + 1u) & 7u);
                for (j = 0; j < 8u; j++) set.etune[j] = set.eslots[set.eslot][j];
                dirty = 1; t_change = fm1_ms; status_drawn = tune_drawn = ~0u;
            }
            save_down = 0;
        }
        if (b & (1u << BTN_FX)) g_fxheld = 1;   /* FX tapped: the tail frozen / let go; held: ALGORITHM is CHORALE */
        if (rel & (1u << BTN_FX)) {
            if (g_fxheld && !fx_used) { freeze ^= 1u; fx_set(set.space, 0, freeze, set.size); }
            g_fxheld = 0; fx_used = 0;
        }
        {                                       /* SELECT the space, ALGORITHM DOOM (FX held: CHORALE): on every page */
            int32_t c;
            uint32_t chg = 0;
            if ((e = link_enc_take(ENC_SELECT)) != 0) {
                if (page == 2u) { c = (int32_t)set.att + e; set.att = (uint8_t)(c < 0 ? 0 : c >= (int32_t)NTIME ? (int32_t)NTIME - 1 : c); synth_apply(); }   /* (MORE: ATTACK) */
                else { c = (int32_t)set.space + e; set.space = (uint8_t)(c < 0 ? 0 : c >= (int32_t)FX_NSPACE ? (int32_t)FX_NSPACE - 1 : c); }
                chg = 1;
            }
            if ((e = link_enc_take(ENC_ALGORITHM)) != 0) {
                if (page == 2u) { c = (int32_t)set.rel + e; set.rel = (uint8_t)(c < 0 ? 0 : c >= (int32_t)NTIME ? (int32_t)NTIME - 1 : c); synth_apply(); }   /* (MORE: RELEASE) */
                else if (g_fxheld) { c = (int32_t)set.dark + e; set.dark = (uint8_t)(c < 0 ? 0 : c >= (int32_t)NAMT ? (int32_t)NAMT - 1 : c); p_chor = set.dark; fx_used = 1; }
                else if (set.eng == 5u) { c = (int32_t)set.fdrive + e; set.fdrive = (uint8_t)(c < 0 ? 0 : c >= (int32_t)NAMT ? (int32_t)NAMT - 1 : c); p_fdrive = set.fdrive; }
                else if (set.eng == 4u) { c = (int32_t)set.edrive + e; set.edrive = (uint8_t)(c < 0 ? 0 : c >= (int32_t)NAMT ? (int32_t)NAMT - 1 : c); p_edrive = set.edrive; }   /* (LYR: its own DRIVE) */
                else { c = (int32_t)set.doom + e; set.doom = (uint8_t)(c < 0 ? 0 : c > 32 ? 32 : c); p_doom = set.doom; }
                chg = 1;
            }
            if (chg) { fx_set(set.space, 0, freeze, set.size); dirty = 1; t_change = fm1_ms; }
        }
        if (b & (1u << BTN_PLAY)) clock_toggle();
        if (b & (1u << BTN_GLO)) page = page == 1u ? 0 : 1u;
        if (b & (1u << BTN_EDIT)) page = page == 2u ? 0 : 2u;
        if (b & (1u << BTN_ENV) && set.eng >= 3u && set.eng != 6u) page = page == 3u ? 0 : 3u;   /* VOICES: engine D has more; DELAY: so has E */
        if (b & (1u << BTN_LFO) && set.eng == 5u) page = page == 5u ? 0 : 5u;   /* OSC: NTRON's SYNC and PWM */
        if (b & (1u << BTN_LFO) && set.eng == 4u) page = page == 4u ? 0 : 4u;   /* TUNE: LYRA's eight voices */
        if (b & (1u << BTN_HOME)) page = 0;
#ifdef SLOT_N                                   /* more than one firmware in the flash: HOME held 1.5 s wakes the next */
        {
            static uint32_t home_t, home_on;
            if (b & (1u << BTN_HOME)) { home_t = fm1_ms; home_on = 1; }
            if (home_on && !pick && !home_go && fm1_ms - home_t > 500u) { pick = 1; pick_sel = SLOT_N; pick_drawn = ~0u; }
            if (pick) {                         /* PRESETS is the list's while it shows (over those that are not there) */
                int32_t pe = link_enc_take(ENC_PRESETS);
                for (; pe > 0; pe--) do pick_sel = (pick_sel + 1u) % SLOT_COUNT; while (!slot_there(pick_sel));
                for (; pe < 0; pe++) do pick_sel = (pick_sel + SLOT_COUNT - 1u) % SLOT_COUNT; while (!slot_there(pick_sel));
            }
            if (rel & (1u << BTN_HOME)) {
                home_on = 0;
                if (pick) {
                    pick = 0;
                    if (pick_sel != SLOT_N) { home_go = 1u + pick_sel; home_t = fm1_ms; } else pick_close = 1;
                }
            }
            if (home_go) {                      /* the way out closes (35 ms), a few blocks of nothing, then the other wakes */
                sv_duck = 1;
                if (sv_shut > 6u || fm1_ms - home_t > 400u) slot_goto(home_go - 1u);
            }
        }
#endif
        if ((page == 3u && (set.eng < 3u || set.eng == 6u)) || (page == 4u && set.eng != 4u) || (page == 5u && set.eng != 5u)) page = 0;
        if (page == 1u && (e = link_enc_take(ENC_PRESETS)) != 0) {   /* GLOBAL: PRESETS is LIGHTS there */
            int32_t c = (int32_t)set.lights + e;
            set.lights = (uint8_t)(c < 0 ? 0 : c > 8 ? 8 : c);
            fm1_led_backlight(LIGHT_NS[set.lights]);
            dirty = 1; t_change = fm1_ms; page_drawn = ~0u;
        }
        if ((e = link_enc_take(ENC_PRESETS)) != 0) {   /* detents turned since the last call */
            int32_t c = (int32_t)set.eng + e;
            c = c < 0 ? 0 : c >= (int32_t)NENG ? (int32_t)NENG - 1 : c;
            if ((uint8_t)c != set.eng) {        /* the other engine: what sounds goes on in its own, the keys and the screen are the new one's */
                set.eng = (uint8_t)c;
                if (page >= 3u) page = 0;
                synth_apply();
                draw_head();
                lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = ~0u;
                dirty = 1; t_change = fm1_ms;
            }
        }
        if (page == 1u) {                       /* GLOBAL */
            int32_t c;
            uint32_t chg = 0;
            if ((e = link_enc_take(ENC_KNOB1)) != 0) { c = (int32_t)set.ch + e; set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c); chg = 1; }
            if ((e = link_enc_take(ENC_KNOB2)) != 0) { set.sync_int = e > 0; clock_set_sync(set.sync_int); chg = 1; }
            if ((e = link_enc_take(ENC_KNOB3)) != 0) { c = (int32_t)set.tempo + e; set.tempo = (uint8_t)(c < 40 ? 40 : c > 240 ? 240 : c); clk_tempo = set.tempo; chg = 1; }
            if ((e = link_enc_take(ENC_KNOB4)) != 0) { set.click = e > 0; click_on = set.click; chg = 1; }
            if (b & (1u << BTN_REC)) { clock_tap(); set.tempo = (uint8_t)clk_tempo; chg = 1; }
            if (b & (1u << BTN_SEL)) { link_set(link_mode + 1u); set.link = link_mode; chg = 1; }
            if (chg) { dirty = 1; t_change = fm1_ms; page_drawn = ~0u; }
            if (link_mode == 2u) { all_off(); continue; }
        }
        else {                                  /* the keyboard page: the swarm's four knobs; MORE: SIZE, ATTACK, RELEASE */
            int32_t c;
            uint32_t chg = 0;
#define TURN(enc, field, count) if ((e = link_enc_take(enc)) != 0) { c = (int32_t)(field) + e; (field) = (uint8_t)(c < 0 ? 0 : c >= (int32_t)(count) ? (int32_t)(count) - 1 : c); chg = 1; g_touch = (uint8_t)(((enc) - ENC_KNOB1) | (page ? 128u : 0u)); }
            if (page == 4u) {                   /* TUNE: the voice touched last, by semitones and by eighths of one */
                if ((e = link_enc_take(ENC_KNOB1)) != 0) { c = (int32_t)set.etune[g_esel & 7u] + e * 8; set.etune[g_esel & 7u] = (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c); chg = 1; g_touch = 128u; }
                if ((e = link_enc_take(ENC_KNOB2)) != 0) { c = (int32_t)set.etune[g_esel & 7u] + e; set.etune[g_esel & 7u] = (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c); chg = 1; g_touch = 129u; }
                link_enc_take(ENC_KNOB3);
                if ((e = link_enc_take(ENC_KNOB4)) != 0) {   /* KNOB 4: which voice, 1 .. 8 (a white key picks it too); nothing to save */
                    c = (int32_t)(g_esel & 7u) + e; c = c < 0 ? 0 : c > 7 ? 7 : c;
                    if ((uint8_t)c != g_esel) { g_esel = (uint8_t)c; status_drawn = ~0u; }   /* (the bars are drawn again below: tune_drawn) */
                }
                if (chg) draw_params();
            } else if (page == 5u) {
                TURN(ENC_KNOB1, set.fsync, NAMT)
                TURN(ENC_KNOB2, set.fpwm, NAMT)
                TURN(ENC_KNOB3, set.fpwr, NAMT)
                link_enc_take(ENC_KNOB4);
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 8u) {
                TURN(ENC_KNOB1, set.igr, NAMT)
                TURN(ENC_KNOB2, set.iden, NAMT)
                TURN(ENC_KNOB3, set.ispr, NAMT)
                TURN(ENC_KNOB4, set.isca, NAMT)
                if (chg) draw_params();
            } else if (page == 3u && set.eng == 8u) {
                TURN(ENC_KNOB1, set.iscan, NAMT)
                TURN(ENC_KNOB2, set.irev, NAMT)
                TURN(ENC_KNOB3, set.ishp, NAMT)
                TURN(ENC_KNOB4, set.ilock, 2u)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 7u) {
                TURN(ENC_KNOB1, set.hch, NAMT)
                TURN(ENC_KNOB2, set.hpa, NAMT)
                TURN(ENC_KNOB3, set.hbr, NAMT)
                TURN(ENC_KNOB4, set.hmo, NAMT)
                if (chg) draw_params();
            } else if (page == 3u && set.eng == 7u) {
                TURN(ENC_KNOB1, set.hdet, NAMT)
                TURN(ENC_KNOB2, set.hstr, NAMT)
                TURN(ENC_KNOB3, set.hgla, NAMT)
                TURN(ENC_KNOB4, set.htide, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 6u) {
                TURN(ENC_KNOB1, set.gbody, NBODY)
                TURN(ENC_KNOB2, set.gexc, 17u)
                TURN(ENC_KNOB3, set.gpress, NAMT)
                TURN(ENC_KNOB4, set.gdamp, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 5u) {
                TURN(ENC_KNOB1, set.fshape, 33u)
                TURN(ENC_KNOB2, set.fdet, NAMT)
                TURN(ENC_KNOB3, set.fcut, 33u)
                TURN(ENC_KNOB4, set.fres, NAMT)
                if (chg) draw_params();
            } else if (page == 3u && set.eng == 5u) {
                TURN(ENC_KNOB1, set.fmode, NAMT)
                TURN(ENC_KNOB2, set.frate, NAMT)
                TURN(ENC_KNOB3, set.fdepth, NAMT)
                TURN(ENC_KNOB4, set.fnoise, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 4u) {
                TURN(ENC_KNOB1, set.esharp, NAMT)
                TURN(ENC_KNOB2, set.efm, NAMT)
                TURN(ENC_KNOB3, set.etime, NAMT)
                TURN(ENC_KNOB4, set.efb, NAMT)
                if (chg) draw_params();
            } else if (page == 3u && set.eng == 4u) {
                TURN(ENC_KNOB1, set.emix, NAMT)
                TURN(ENC_KNOB2, set.erate, NAMT)
                TURN(ENC_KNOB3, set.edepth, NAMT)
                TURN(ENC_KNOB4, set.edist, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 3u) {
                TURN(ENC_KNOB1, set.dvowel, 33u)
                TURN(ENC_KNOB2, set.dchoir, NAMT)
                TURN(ENC_KNOB3, set.dbreath, NAMT)
                TURN(ENC_KNOB4, set.dmove, NAMT)
                if (chg) draw_params();
            } else if (page == 3u) {
                TURN(ENC_KNOB1, set.dharm, NAMT)
                TURN(ENC_KNOB2, set.dghost, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 2u) {
                TURN(ENC_KNOB1, set.cmodel, NMODEL)
                TURN(ENC_KNOB2, set.cring, NRING)
                TURN(ENC_KNOB3, set.cdust, NAMT)
                TURN(ENC_KNOB4, set.cbright, NAMT)
                if (chg) draw_params();
            } else if (page == 0u && set.eng == 1u) {
                TURN(ENC_KNOB1, set.btone, 33u)
                TURN(ENC_KNOB2, set.bbed, NAMT)
                TURN(ENC_KNOB3, set.bair, 33u)
                TURN(ENC_KNOB4, set.bmetal, NAMT)
                if (chg) draw_params();
            } else if (page == 0u) {
                TURN(ENC_KNOB1, set.spread, NSPREAD)
                TURN(ENC_KNOB2, set.warp, NWARP)
                TURN(ENC_KNOB3, set.color, NCOLOR)
                TURN(ENC_KNOB4, set.horn, NAMT)
                if (chg) draw_params();
            } else {
                if (set.eng == 8u) { TURN(ENC_KNOB1, set.isrc, 2u) } else if (set.eng == 7u) { TURN(ENC_KNOB1, set.htim, NAMT) } else if (set.eng == 6u) { TURN(ENC_KNOB1, set.gscale, NAMT) } else if (set.eng == 5u) { TURN(ENC_KNOB1, set.fint, 7u) } else if (set.eng == 4u) { TURN(ENC_KNOB1, set.esrc, NAMT) } else if (set.eng == 3u) { TURN(ENC_KNOB1, set.dthroat, NAMT) } else if (set.eng == 2u) { TURN(ENC_KNOB1, set.csub, NAMT) } else if (set.eng == 1u) { TURN(ENC_KNOB1, set.bsub, NAMT) } else { TURN(ENC_KNOB1, set.mass, NAMT) }
                TURN(ENC_KNOB2, set.drift, NAMT)
                TURN(ENC_KNOB3, set.abyss, NAMT)
                TURN(ENC_KNOB4, set.size, FX_NSIZE)
                if (chg) draw_params();
            }
            if (chg) { synth_apply(); fx_set(set.space, 0, freeze, set.size); dirty = 1; t_change = fm1_ms; }
        }
        midi_ch = set.ch;

        midi_poll(0);

        oct = (int8_t)set.oct;
        base = (uint32_t)((int32_t)KEY0 + 12 * (set.eng == 4u ? 0 : oct));   /* (LYRA: the keys are sensors, whatever the octave) */
        for (k = 0; k < NV; k++) {              /* what sounds, on the keys of this octave: this engine's, the others' */
            uint32_t in = voice[k].note >= base && voice[k].note < base + 27u;
            if (!voice[k].gate) continue;
            if (voice[k].eng != set.eng) { if (in) oth |= 1u << (voice[k].note - base); }
            else if (in) lit |= 1u << (voice[k].note - base);
            else edge |= voice[k].note < base ? 1u : 2u;
        }
        for (k = 0; k < NE; k++) p_etune[k] = (int32_t)set.etune[k] * 512 + oct * 49152;   /* (the octave moves all eight) */
        if (set.eng == 4u)
            for (k = 0; k < 27u; k++)
                if (e_sensor(base + k) < NE && (e_gate >> e_sensor(base + k) & 1u)) lit |= 1u << k;
        if (page == 4u && (g_esel | e_gate << 8) != tune_drawn) { tune_drawn = g_esel | e_gate << 8; draw_params(); }
        for (k = 0; k < 27u; k++)
            fm1_led_key(KEY_LED(k), lit >> k & 1u);
        fm1_led_key(BTN_OCT_DOWN, oct < 0);
        fm1_led_key(BTN_OCT_UP, oct > 0);
        fm1_led_key(BTN_GLO, page == 1u);
        fm1_led_key(BTN_EDIT, page == 2u);
        fm1_led_key(BTN_ENV, page == 3u);
        fm1_led_key(BTN_LFO, page >= 4u);
        fm1_led_key(BTN_ARP, hold);
        {                                       /* SAVE: lit while the tuning is not what its memory holds */
            uint32_t j, mod = 0;
            for (j = 0; j < 8u; j++) mod |= set.etune[j] != set.eslots[set.eslot & 7u][j];
            fm1_led_key(BTN_SAVE, dirty || (set.eng == 4u && mod));   /* (and, in every engine: while something is not saved) */
        }
        fm1_led_key(BTN_FX, freeze);
        {
            static uint32_t beat_seen, beat_t;   /* PLAY: lit while it runs, out for a moment on each beat */
            if (clk_ui_beat != beat_seen) { beat_seen = clk_ui_beat; beat_t = fm1_ms; }
            fm1_led_key(BTN_PLAY, clk_run && fm1_ms - beat_t > 90u);
        }
#if BOARD_SMK37
        for (k = 0; k < 16u; k++) {             /* a pad glows lilac while its key sounds */
            uint32_t w = k < 8u ? k + 8u : k - 8u, on = lit >> WHITE[w] & 1u;
            padled_set(k, on ? 90 : 4, on ? 60 : 2, on ? 128 : 8);
        }
        padled_flush();                         /* (sends only what changed) */
#endif

        idle_ok = 1;                            /* the drawing below may read MIDI meanwhile (LCD_IDLE) */
#ifdef SLOT_N
        if (pick || home_go) { if (pick_drawn != pick_sel) pick_draw(); idle_ok = 0; continue; }   /* the list: nothing else is drawn under it */
        if (pick_close) {
            pick_close = 0; splash = 0;
            lcd_fill(0, 0, 240, 240, C_BLACK); draw_head();
            lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = tune_drawn = ~0u;
        }
#endif
        if (splash) {                           /* the start-up screen: nothing else is drawn till it is over */
            if (fm1_ms - splash_t0 < SPLASH_MS && !down && !b && !dirty) { splash_draw(fm1_ms - splash_t0); idle_ok = 0; continue; }
            splash = 0;
            draw_head();
            lit_drawn = fx_drawn = status_drawn = midi_drawn = page_drawn = tune_drawn = ~0u;
        }
        if (page != (page_drawn & 0xFFu) || page_drawn == ~0u) {
            page_drawn = page; g_page = (uint8_t)page;
            if (page == 1u) { lcd_fill(0, 0, 240, 54, C_BLACK); draw_bar(); draw_global(); load_t = fm1_ms; }   /* (the bar too: after a second page it was that page's small one, with a piece of its first row under it) */
            else { lcd_fill(0, 44, 240, 196, C_BLACK); draw_params(); lit_drawn = fx_drawn = midi_drawn = ~0u; }   /* (from 44: a second page's rows begin there, the first page's bar ends at 52) */
        }
        if (page == 1u && fm1_ms - load_t > 500u) { load_t = fm1_ms; draw_load(); }   /* (GLOBAL: the load, twice a second) */
        if (page != 1u) {                       /* redraw only what changed */
            if (lit != lit_drawn || (oth | edge << 27) != oth_drawn) { lit_drawn = lit; oth_drawn = oth | edge << 27; draw_keys(lit, oth, edge); }
            if ((st = set.space | (uint32_t)set.dark << 8 | freeze << 16 | (uint32_t)set.size << 17 | (uint32_t)set.att << 21 | (uint32_t)set.rel << 25 | page << 29) != fx_drawn || (set.doom | g_fxheld << 8 | (uint32_t)set.edrive << 9 | (uint32_t)set.eng << 14 | (uint32_t)set.fdrive << 18) != fx_drawn2) { fx_drawn = st; fx_drawn2 = set.doom | g_fxheld << 8 | (uint32_t)set.edrive << 9 | (uint32_t)set.eng << 14 | (uint32_t)set.fdrive << 18; draw_fx(freeze); }
        }
        {                                       /* which engines sound; a note that found no voice: FULL for a second */
            uint32_t em = e_gate ? 16u : 0u, fh = full_hit;
            for (k = 0; k < NV; k++) if (voice[k].gate) em |= 1u << voice[k].eng;
            if (fh != full_seen) { full_seen = fh; full_t = fm1_ms; full_on = 1; }
            if (full_on && fm1_ms - full_t > 1000u) full_on = 0;
            if (saved_on && fm1_ms - saved_t > 1200u) saved_on = 0;
            g_engs = (uint16_t)em; g_full = (uint8_t)full_on; g_saved = (uint8_t)saved_on;
            if ((st = (uint32_t)(oct + 3) | (uint32_t)set.ch << 4 | hold << 12 | em << 13 | full_on << 20 | (uint32_t)set.eng << 21 | saved_on << 27) != status_drawn) { status_drawn = st; draw_status(oct, set.ch, hold); }
            {                                   /* the stripe by the name breathes while this engine sounds (2.4 s, down to a third) */
                uint32_t l = em >> set.eng & 1u ? 84u + (((uint32_t)(sine(fm1_ms * 1789569u) + 32767) * 172u) >> 16) : 256u;
                uint16_t c = RGB((229u * l) >> 8, (53u * l) >> 8, (43u * l) >> 8);
                if (c != g_stripe) {
                    g_stripe = c;
                    if (PG_A) lcd_fill(12, 7, 6, 10, c); else lcd_fill(12, 6, 4, 40, c);
                }
            }
        }
        idle_ok = 0;

        (void)t_change;                         /* (when something was last changed: the save by itself went by it) */
        if (sv_req) {                           /* SAVE held: at once where nothing comes out (a quarter second of it), else with the
                                                 * way out closed for the moment (six blocks shut: what was on its way is out) */
            if (sv_still >= 43u || sv_shut >= 6u) {
                set_check();
                settings_save(&set, sizeof set);
                dirty = 0; sv_req = 0; sv_duck = 0;
                saved_on = 1; saved_t = fm1_ms;
            } else sv_duck = 1;
        } else sv_duck = SLOT_DUCK;
    }
}
