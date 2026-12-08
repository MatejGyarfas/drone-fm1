/* SPDX-License-Identifier: GPL-3.0-only */
/* The firmware and the calls around it, one translation unit (see drone_core.h). */
#define DINGHY_HOST 1
#define DRONE_PLUGIN 1
#include "../firmware/src/dinghy.c"
#include "drone_core.h"

static int32_t plug_blk[2u * HALF_FRAMES];
static uint32_t plug_have, plug_owed;
static uint8_t plug_pend[SECTOR_MAX];
static _Atomic int plug_pend_n;
static _Atomic int plug_lock;

static void plug_co(void) { app_main(); }
void drone_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    getcontext(&plug_cc);
    plug_cc.uc_stack.ss_size = 1u << 20;
    plug_cc.uc_stack.ss_sp = malloc(plug_cc.uc_stack.ss_size);
    plug_cc.uc_link = &plug_mc;
    makecontext(&plug_cc, plug_co, 0);
    swapcontext(&plug_mc, &plug_cc);            /* it starts up, as far as its first pass */
}
static void plug_state_apply(const uint8_t *p, int n)
{
    host_save(host_set, SECTOR_MAX, p, (uint32_t)n);
    set_load();                                 /* (an older firmware's settings: brought up to this one's) */
    plug_dirty = 1;
}
void drone_render(float *l, float *r, int n)
{
    int i = 0, pn;
    while (atomic_exchange(&plug_lock, 1)) ;
    if ((pn = atomic_load(&plug_pend_n)) > 0) { plug_state_apply(plug_pend, pn); atomic_store(&plug_pend_n, 0); }
    while (i < n) {
        if (!plug_have) {
            plug_owed += HALF_FRAMES * 1000u;   /* the milliseconds this block is worth: a pass of the main loop each */
            while (plug_owed >= FS) { plug_owed -= FS; swapcontext(&plug_mc, &plug_cc); }
            memset(plug_blk, 0, sizeof plug_blk);
            app_audio(plug_blk, HALF_FRAMES);
            plug_have = HALF_FRAMES;
        }
        while (plug_have && i < n) {
            uint32_t k = HALF_FRAMES - plug_have;
            int32_t a = plug_blk[2u * k], b = plug_blk[2u * k + 1u];
            a = a > 32767 ? 32767 : a < -32767 ? -32767 : a;
            b = b > 32767 ? 32767 : b < -32767 ? -32767 : b;
            l[i] = (float)a * (1.0f / 32768.0f); r[i] = (float)b * (1.0f / 32768.0f);
            plug_have--; i++;
        }
    }
    atomic_store(&plug_lock, 0);
}
void drone_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
#ifdef MIDI_RT_HOOK
    if (st >= 0xF8u) MIDI_RT_HOOK(st);
#endif
    mq[mq_w % 256u][0] = st; mq[mq_w % 256u][1] = d1; mq[mq_w % 256u][2] = d2; mq[mq_w % 256u][3] = 1;
    mq_w++;
}
static uint8_t *plug_field(int id, uint32_t *count)    /* the setting a parameter is, and how many values it has */
{
    static uint8_t none;
    uint32_t e = set.eng % NENG, k = (uint32_t)(id - DRONE_P_KNOB1);
    *count = NAMT;
    switch (id) {
    case DRONE_P_ENGINE: *count = NENG; return &set.eng;
    case DRONE_P_KNOB1: case DRONE_P_KNOB2: case DRONE_P_KNOB3: case DRONE_P_KNOB4:
        switch (e) {
        case 0: { uint8_t *f[4] = {&set.spread, &set.warp, &set.color, &set.horn}; const uint32_t c[4] = {NSPREAD, NWARP, NCOLOR, NAMT}; *count = c[k]; return f[k]; }
        case 1: { uint8_t *f[4] = {&set.btone, &set.bbed, &set.bair, &set.bmetal}; const uint32_t c[4] = {33, NAMT, 33, NAMT}; *count = c[k]; return f[k]; }
        case 2: { uint8_t *f[4] = {&set.cmodel, &set.cring, &set.cdust, &set.cbright}; const uint32_t c[4] = {NMODEL, NRING, NAMT, NAMT}; *count = c[k]; return f[k]; }
        case 3: { uint8_t *f[4] = {&set.dvowel, &set.dchoir, &set.dbreath, &set.dmove}; const uint32_t c[4] = {33, NAMT, NAMT, NAMT}; *count = c[k]; return f[k]; }
        case 4: { uint8_t *f[4] = {&set.esharp, &set.efm, &set.etime, &set.efb}; return f[k]; }
        case 5: { uint8_t *f[4] = {&set.fshape, &set.fdet, &set.fcut, &set.fres}; const uint32_t c[4] = {33, NAMT, 33, NAMT}; *count = c[k]; return f[k]; }
        case 8: { uint8_t *f[4] = {&set.igr, &set.iden, &set.ispr, &set.isca}; return f[k]; }
        case 7: { uint8_t *f[4] = {&set.hch, &set.hpa, &set.hbr, &set.hmo}; return f[k]; }
        default: { uint8_t *f[4] = {&set.gbody, &set.gexc, &set.gpress, &set.gdamp}; const uint32_t c[4] = {NBODY, NAMT, NAMT, NAMT}; *count = c[k]; return f[k]; }
        }
    case DRONE_P_MORE1:
        switch (e) {
        case 0: return &set.mass;
        case 1: { static uint8_t none; *count = 1; none = 0; return &none; }   /* (LAYERS has nothing there) */
        case 2: return &set.csub;
        case 3: return &set.dthroat;
        case 4: return &set.esrc;
        case 5: *count = 7; return &set.fint;
        case 8: *count = 2; return &set.isrc;
        case 7: return &set.htim;
        default: return &set.gscale;
        }
    case DRONE_P_DRIFT: return &set.drift;
    case DRONE_P_ABYSS: return &set.abyss;
    case DRONE_P_SIZE: *count = FX_NSIZE; return &set.size;
    case DRONE_P_SPACE: *count = FX_NSPACE; return &set.space;
    case DRONE_P_DOOM: if (e != 4u && e != 5u) *count = 33; return e == 4u ? &set.edrive : e == 5u ? &set.fdrive : &set.doom;
    case DRONE_P_ATTACK: *count = NTIME; return &set.att;
    case DRONE_P_RELEASE: *count = NTIME; return &set.rel;
    case DRONE_P_CHORALE: return &set.dark;
    case DRONE_P_OCT: *count = 7; return &set.oct;
    }
    *count = 1;
    return &none;
}
int drone_param_count(int id) { uint32_t c; plug_field(id, &c); return (int)c; }
int drone_param_get(int id)
{
    uint32_t c;
    uint8_t *f = plug_field(id, &c);
    return id == DRONE_P_OCT ? (int)(int8_t)*f + 3 : (int)*f;
}
void drone_param_set(int id, int v)
{
    uint32_t c;
    uint8_t *f = plug_field(id, &c);
    v = v < 0 ? 0 : v >= (int)c ? (int)c - 1 : v;
    if (id == DRONE_P_OCT) v -= 3;
    if (*f == (uint8_t)v) return;
    if (id == DRONE_P_ENGINE && (*f == 4u || v == 4)) all_off();   /* (LYR's voices are its own: nothing is carried over) */
    *f = (uint8_t)v;
    plug_dirty = 1;
}
void drone_enc(int enc, int detents) { if (enc >= 0 && enc < HOST_NENC) atomic_fetch_add(&plug_enc_in[enc], detents); }
void drone_button(int btn, int down)
{
    if (btn < 0 || btn >= DRONE_NBTN) return;
    if (down) atomic_fetch_or(&plug_btn_in, 1u << btn); else atomic_fetch_and(&plug_btn_in, ~(1u << btn));
}
uint64_t drone_leds(void) { return atomic_load(&host_leds); }
const uint16_t *drone_screen(void) { return fb; }
int drone_state_size(void) { return (int)sizeof set; }
void drone_state_get(void *p)
{
    int pn;
    while (atomic_exchange(&plug_lock, 1)) ;
    pn = atomic_load(&plug_pend_n);
    if (pn == (int)sizeof set) memcpy(p, plug_pend, sizeof set);   /* (set, and no sound asked for since) */
    else memcpy(p, &set, sizeof set);
    atomic_store(&plug_lock, 0);
}
void drone_state_set(const void *p, int n)
{
    if (n <= 0 || n > (int)SECTOR_MAX) return;
    while (atomic_exchange(&plug_lock, 1)) ;
    memcpy(plug_pend, p, (size_t)n);
    atomic_store(&plug_pend_n, n);
    atomic_store(&plug_lock, 0);
}
