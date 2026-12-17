/* SPDX-License-Identifier: GPL-3.0-only */
/* Slots: more than one firmware in the app area, each linked to run from its own place (tools/build_slots.py).
 * The SPL always starts slot 0; its first lines (platform.c fm1_cstart) look at one word of RAM that a warm reset
 * keeps and hand over to the slot it names, if one is there. A firmware picks another slot by writing that word
 * and resetting the chip: nothing is written to the flash, and each slot wakes with the whole machine to itself.
 * The word is taken as it is read: a crash, the watchdog or any other reset after that starts slot 0 again, so a
 * slot that does not run cannot keep the machine. After a power-on the word is not ours: slot 0. */
#pragma once
#include <stdint.h>

#define FM1_SLOT_WORD (*(volatile uint32_t *)0x01C7FD40u)   /* the last words of NOINIT, below the protected top */
#define FM1_SLOT_MAGIC 0x534C5400u              /* "SLT" and the slot's number */
#ifndef FM1_SLOT_OFFS
#define FM1_SLOT_OFFS 0u, 0x40000u              /* where each firmware begins in the app area (tools/build_slots.py says) */
#endif
static const uint32_t fm1_slot_off[] = {FM1_SLOT_OFFS};
#define FM1_SLOT_ENTRY(n) (0x02000120u + fm1_slot_off[n])
#define FM1_SLOT_STUB 0x00808104u               /* what every firmware begins with: goto +4; rts */

static __attribute__((unused)) uint32_t fm1_slot_take(void)            /* the slot asked for, once: the word is cleared */
{
    uint32_t w = FM1_SLOT_WORD;
    FM1_SLOT_WORD = 0;
    return (w & 0xFFFFFF00u) == FM1_SLOT_MAGIC ? w & 0xFFu : 0u;
}
/* A warm hand-over: the firmware before left the audio out running (codec, clocks, DMA: nothing of it is touched, so
 * nothing is heard) from a buffer at this address. The next one joins it if its own buffer is at the same place. */
#define FM1_SLOT_WARM (*(volatile uint32_t *)0x01C7FD44u)
/* Slot 0 looked up which firmware ran last and woke it (platform.c slot_boot): set before that jump, so a reset that
 * comes back to slot 0 (a crash there, the watchdog) stays in slot 0 instead of trying again. A power-on clears it. */
#define FM1_SLOT_TRY (*(volatile uint32_t *)0x01C7FD48u)
static __attribute__((unused)) int fm1_slot_boot_free(void)   /* 1: slot 0 may wake the firmware that ran last (asked once a start) */
{
    uint32_t tried = FM1_SLOT_TRY == FM1_SLOT_MAGIC;
    FM1_SLOT_TRY = 0;
    return !tried && !*(volatile uint32_t *)0x01C7FD44u;   /* (not handed over warm: FM1_SLOT_WARM, read later) */
}
static __attribute__((unused)) void fm1_slot_boot_mark(void) { FM1_SLOT_TRY = FM1_SLOT_MAGIC; }
/* So every firmware in the flash keeps its audio buffer here: 4 KiB of NOINIT that none of them links anything into
 * (two halves of 256 frames, stereo, 32 bit: the same DMA length in each, or the hand-over is not a warm one). */
#define FM1_SLOT_ABUF 0x01C7E000u
#define FM1_SLOT_HALF_FRAMES 256u
static __attribute__((unused)) void fm1_slot_warm_set(uint32_t buf) { FM1_SLOT_WARM = buf; }
static __attribute__((unused)) uint32_t fm1_slot_warm_take(void) { uint32_t w = FM1_SLOT_WARM; FM1_SLOT_WARM = 0; return w; }
static __attribute__((unused)) void fm1_slot_set(uint32_t n) { FM1_SLOT_WORD = FM1_SLOT_MAGIC | (n & 0xFFu); }
static __attribute__((unused)) int fm1_slot_present(uint32_t n) { return *(const volatile uint32_t *)FM1_SLOT_ENTRY(n) == FM1_SLOT_STUB; }
static __attribute__((unused)) void fm1_slot_jump(uint32_t n) { ((void (*)(void))FM1_SLOT_ENTRY(n))(); }
