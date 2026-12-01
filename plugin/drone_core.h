/* SPDX-License-Identifier: GPL-3.0-only */
/* DRONE (the FM-1 firmware in firmware/src/dinghy.c) as a library: the firmware itself, unchanged, behind a few calls.
 * One instance a process (the firmware's state is global). drone_render and drone_midi and drone_param_set from the
 * audio thread; the rest from any thread. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { DRONE_P_ENGINE, DRONE_P_KNOB1, DRONE_P_KNOB2, DRONE_P_KNOB3, DRONE_P_KNOB4, DRONE_P_MORE1, DRONE_P_DRIFT, DRONE_P_ABYSS,
       DRONE_P_SIZE, DRONE_P_SPACE, DRONE_P_DOOM, DRONE_P_ATTACK, DRONE_P_RELEASE, DRONE_P_CHORALE, DRONE_P_OCT, DRONE_NPARAM };
enum { DRONE_BTN_OCT_DOWN, DRONE_BTN_OCT_UP, DRONE_BTN_FX, DRONE_BTN_SEL, DRONE_BTN_ENV, DRONE_BTN_LFO, DRONE_BTN_EDIT, DRONE_BTN_GLO,
       DRONE_BTN_HOME, DRONE_BTN_SAVE, DRONE_BTN_ARP, DRONE_BTN_SEQ, DRONE_BTN_PLAY, DRONE_BTN_REC, DRONE_NBTN };
enum { DRONE_ENC_SELECT, DRONE_ENC_ALGORITHM, DRONE_ENC_KNOB1, DRONE_ENC_KNOB2, DRONE_ENC_KNOB3, DRONE_ENC_KNOB4, DRONE_ENC_PRESETS, DRONE_NENC };
void drone_init(void);                                   /* once */
void drone_render(float *l, float *r, int n);            /* n frames at 44.1 kHz, -1 .. 1 */
void drone_midi(uint8_t st, uint8_t d1, uint8_t d2);     /* a MIDI message in (taken up within a millisecond of sound) */
int drone_param_count(int id);                           /* how many values it has now (the knobs': by the engine) */
int drone_param_get(int id);                             /* 0 .. count - 1 */
void drone_param_set(int id, int v);
void drone_enc(int enc, int detents);                    /* the panel: an encoder turned */
void drone_button(int btn, int down);                    /*            a button pressed, let go */
uint64_t drone_leds(void);                               /* bit n: button n's light (14..40: the keys') */
const uint16_t *drone_screen(void);                      /* 240 x 240, RGB565 */
int drone_state_size(void);
void drone_state_get(void *p);                           /* the settings, as the firmware saves them */
void drone_state_set(const void *p, int n);              /* (an older firmware's too) */
#ifdef __cplusplus
}
#endif
