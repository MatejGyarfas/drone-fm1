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
#ifndef FM1_SLOT_STEP
#define FM1_SLOT_STEP 0x40000u                  /* a slot: 256 KiB of the app area (tools/build_slots.py says) */
#endif
#define FM1_SLOT_ENTRY(n) (0x02000120u + (uint32_t)(n) * FM1_SLOT_STEP)
#define FM1_SLOT_STUB 0x00808104u               /* what every firmware begins with: goto +4; rts */

static uint32_t fm1_slot_take(void)            /* the slot asked for, once: the word is cleared */
{
    uint32_t w = FM1_SLOT_WORD;
    FM1_SLOT_WORD = 0;
    return (w & 0xFFFFFF00u) == FM1_SLOT_MAGIC ? w & 0xFFu : 0u;
}
/* A warm hand-over: the firmware before left the audio out running (codec, clocks, DMA: nothing of it is touched, so
 * nothing is heard) from a buffer at this address. The next one joins it if its own buffer is at the same place. */
#define FM1_SLOT_WARM (*(volatile uint32_t *)0x01C7FD44u)
static void fm1_slot_warm_set(uint32_t buf) { FM1_SLOT_WARM = buf; }
static uint32_t fm1_slot_warm_take(void) { uint32_t w = FM1_SLOT_WARM; FM1_SLOT_WARM = 0; return w; }
static void fm1_slot_set(uint32_t n) { FM1_SLOT_WORD = FM1_SLOT_MAGIC | (n & 0xFFu); }
static int fm1_slot_present(uint32_t n) { return *(const volatile uint32_t *)FM1_SLOT_ENTRY(n) == FM1_SLOT_STUB; }
static void fm1_slot_jump(uint32_t n) { ((void (*)(void))FM1_SLOT_ENTRY(n))(); }
