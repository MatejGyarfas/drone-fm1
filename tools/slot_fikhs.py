#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""FIKH-S as one of the firmwares in the flash (tools/build_slots.py; firmware/hal/fm1_slot.h).

FIKH-S is swtdr34mz's (https://github.com/swtdr34mz-afk/FIKH-S, MPL-2.0), on fm1-base (Charles Vestal) and felucca-bsp
(Leo Kuroshita). Nothing of it is kept in this repository: this takes its release as it is into scratch/fikh-s (git
ignores scratch/), changes there what a firmware that shares the flash needs, and builds it with its own tools.

What is changed, each time from the clean checkout:
  where it runs      linked at its slot's address, not the app area's start; its reset-kept RAM above DRONE's
  the audio out      a half of 256 frames at fm1_slot.h's FM1_SLOT_ABUF, as every firmware here has it (it renders
                     its own 128 frames twice a half), so one hands the running output to the next and nothing is
                     heard; USB audio is left out (its timing is set for a half of the app's block)
  its settings       two sectors at 0xDE000, not 0xFC000: that one is DRONE's
  its opening        left out: it took the first key pressed after a hand-over to end it
  the list           HOME held half a second shows the firmwares in the flash, PRESETS moves through them while
                     HOME stays down, letting go wakes the one chosen (as in DRONE)
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIR = ROOT / "scratch" / "fikh-s"
REPO = "https://github.com/swtdr34mz-afk/FIKH-S.git"
TAG = "v0.5.0"
APP_XIP = 0x02000120
APP_SLOT = 0x8DFBC


def run(*a, cwd=None, env=None):
    r = subprocess.run(a, cwd=cwd, env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    if r.returncode:
        raise SystemExit(f"slot_fikhs: {' '.join(map(str, a[:4]))} ...\n{r.stdout[-3000:]}\n{r.stderr[-3000:]}")
    return r.stdout


def prepare():
    """the release, clean: scratch/fikh-s and its two submodules as their commits have them"""
    if not (DIR / ".git").exists():
        DIR.parent.mkdir(parents=True, exist_ok=True)
        run("git", "clone", "-q", "--depth", "1", "--branch", TAG, REPO, str(DIR))
    if not (DIR / "fm1-base" / "tools").exists():
        run("git", "submodule", "update", "--init", "--depth", "1", cwd=DIR)
    if not (DIR / "fm1-base" / "bsp" / "chip").exists():
        run("git", "submodule", "update", "--init", "--depth", "1", cwd=DIR / "fm1-base")
    for d in (DIR, DIR / "fm1-base", DIR / "fm1-base" / "bsp"):
        run("git", "checkout", "-q", "-f", cwd=d)


def edit(path, pairs, every=False):
    p = DIR / path
    s = p.read_text()
    for a, b in pairs:
        if (s.count(a) < 1) if every else (s.count(a) != 1):
            raise SystemExit(f"slot_fikhs: {path}: {s.count(a)} x {a[:70]!r}")
        s = s.replace(a, b)
    p.write_text(s)


BSP = r'''/* Part of DRONE's slots (tools/slot_fikhs.py writes this file; firmware/hal/fm1_slot.h). What of the hand-over
 * touches the chip, in felucca-bsp's own terms. */
#pragma once
#include "slot_cfg.h"
#include "fm1_slot.h"
#include "fm1_audio.h"
#include "fm1_guard.h"
#define FM1_SLOT_ABUF_P ((int32_t *)FM1_SLOT_ABUF)
/* the firmware before left the audio out running from our buffer: its pendings cleared, its interrupt ours */
static __attribute__((unused)) void fm1_slot_rejoin(void (*isr)(void), uint32_t prio)
{
    FM1_ALNK_CON2 = 0x0Fu;
    fm1_irq_attach(FM1_IRQ_ALNK0, isr, prio);
}
/* before the jump into another firmware: the top of RAM its start writes, and the PC limit over the whole app area */
static __attribute__((unused)) void fm1_slot_open(void)
{
    fm1_guard_unlock_top();
    fm1__dbg_unlock();
    FM1_PC_LIMIT0_H = 0x02000120u + 0x8DFBCu;
    fm1__dbg_lock();
}
'''

PICK = r'''#ifdef SLOT_N
/* ---- more than one firmware in the flash (DRONE's tools/slot_fikhs.py; fm1_slot.h) ---------------------------------
 * HOME held half a second shows the list, PRESETS moves through it while HOME stays down, letting HOME go wakes the
 * one chosen (this one: nothing happens). The sound goes on under the list; the app's screen and input wait. */
static const char *const SLOT_NAME[SLOT_COUNT] = {SLOT_NAMES};
static int slot_there(uint32_t n) { return n < SLOT_COUNT && (n == SLOT_N || fm1_slot_present(n)); }
static void slot_goto(uint32_t n)                   /* firmware n wakes: no reset, and the audio out is left running */
{
    uint32_t i;
    if (!slot_there(n) || n == SLOT_N)
        n = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_irq_off();
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;                                /* nothing renders any more: what goes round is silence */
    bootguard.pending = 0;                          /* (meant: not a failed boot) */
    bootguard.failed = 0;
    fm1_clock_restore();
    fm1_slot_open();
    fm1_slot_warm_set((uint32_t)(uintptr_t)abuf);
    fm1_slot_jump(n);
}
static int slot_pick(void)                          /* the main loop, every pass: 1 while the list has the screen */
{
    static uint32_t t0, sel, drawn, go_t;
    static uint8_t on, armed, shown, go;
    uint32_t home = plat_buttons() >> B_HOME & 1u, i;
    if (go) {                                       /* the way out closes (35 ms), a few halves of nothing, then the other */
        if (slot_fade > 9u || fm1_ms - go_t > 400u)
            slot_goto(go - 1u);
        return 1;
    }
    if (!home)
        armed = 1;                                  /* (HOME down since the firmware before: not a press) */
    if (!armed)
        return 0;
    if (home && !on) {
        on = 1;
        t0 = fm1_ms;
    }
    if (!home && on) {
        on = 0;
        if (shown) {
            shown = 0;
            if (sel != SLOT_N) {
                go = (uint8_t)(1u + sel);
                go_t = fm1_ms;
                slot_fade = 1;
                return 1;
            }
            app_ui_init();                          /* the app's screen again */
        }
        return 0;
    }
    if (on && !shown && fm1_ms - t0 > 500u) {
        shown = 1;
        sel = SLOT_N;
        drawn = ~0u;
    }
    if (!shown)
        return 0;
    {
        int32_t e = plat_enc(EN_PRESET);
        for (i = 0; i < NE; i++)
            if (i != EN_PRESET)
                (void)plat_enc((int)i);             /* (the other knobs: not the app's while the list shows) */
        for (; e > 0; e--)
            do
                sel = (sel + 1u) % SLOT_COUNT;
            while (!slot_there(sel));
        for (; e < 0; e++)
            do
                sel = (sel + SLOT_COUNT - 1u) % SLOT_COUNT;
            while (!slot_there(sel));
    }
    if (drawn != sel) {
        if (drawn == ~0u) {
            lcd_fill(0, 0, 240, 240, C_BLACK);
            sys_box(0, 14, 240, SYS_S, "SYNTH", C_HI, 1);
            sys_box(0, 214, 240, SYS_S, "TURN PRESETS   LET GO", C_GRAY, 1);
        }
        for (i = 0; i < SLOT_COUNT; i++) {
            uint32_t y = 52u + i * 34u;
            lcd_fill(14, y, 5, 18, i == sel ? C_HI : C_BLACK);
            sys_box(30, y, 136, SYS_B, slot_there(i) ? SLOT_NAME[i] : "-", i == sel ? C_WHITE : C_GRAY, 0);
            sys_box(170, y, 56, SYS_S, i == SLOT_N ? "NOW" : "", C_GRAY, 2);
        }
        drawn = sel;
    }
    return 1;
}
#endif

'''

FADE = r'''#ifdef SLOT_N
    if (slot_fade) {                                /* another firmware was asked for: the way out closes over six halves
                                                     * (35 ms), then nothing leaves */
        uint32_t i, a = slot_fade > 6u ? 0u : (7u - slot_fade) * 4096u / 6u, b = slot_fade >= 6u ? 0u : (6u - slot_fade) * 4096u / 6u;
        for (i = 0; i < 2u * HALF_FRAMES; i++) {
            int32_t g = (int32_t)(a - (a - b) * (i / 2u) / HALF_FRAMES), v = o[i];
            o[i] = (v >> 12) * g + (((v & 0xFFF) * g) >> 12);
        }
        if (slot_fade < 255u)
            slot_fade++;
    }
#endif
'''


def build(n, offs, names):
    """FIKH-S for slot n of the firmwares at offs (the app area's offsets), names the list's -> its image"""
    prepare()
    off = offs[n]
    room = (offs[n + 1] if n + 1 < len(offs) else APP_SLOT) - off
    plain = [x.replace("`", "O") for x in names]    # (its faces have no circled O)
    chip = DIR / "fm1-base" / "bsp" / "chip"
    (chip / "slot_cfg.h").write_text(
        "/* DRONE's tools/slot_fikhs.py writes this file */\n#pragma once\n"
        f"#define SLOT_N {n}\n#define SLOT_COUNT {len(offs)}\n"
        f"#define FM1_SLOT_OFFS {', '.join(f'{x:#x}u' for x in offs)}\n"
        f"#define SLOT_NAMES {', '.join(chr(34) + x + chr(34) for x in plain)}\n")
    (chip / "fm1_slot.h").write_text((ROOT / "firmware" / "hal" / "fm1_slot.h").read_text())
    (chip / "fm1_slot_bsp.h").write_text(BSP)
    edit("fm1.toml", [('screenshot = "site/img/screen-main.png"',
                       'screenshot = "site/img/screen-main.png"\nusb_audio_in = false\nusb_audio_out = false')])
    edit("app.h", [("#define APP_STORE_MAP {0xFC000u, 0xDC000u}", "#define APP_STORE_MAP {0xDE000u, 0xDC000u}")])
    edit("app.c", [("    ui.intro = 1;\n", "    ui.intro = 0;                       /* (one of several firmwares: no opening, it plays at once) */\n")])
    edit("fm1-base/tools/build.py", [("APP_XIP = 0x02000120 ", f"APP_XIP = {APP_XIP + off:#010x} ")])
    edit("fm1-base/device/app.ld", [
        ("ORIGIN = 0x02000120, LENGTH = 0x9DFBC", f"ORIGIN = {APP_XIP + off:#010x}, LENGTH = {room + 0x10000:#x}"),
        ("ORIGIN(XIP) + 0x8DFBC;", f"ORIGIN(XIP) + {room:#x};"),
        ("NOINIT (rw)  : ORIGIN = 0x01C7C000, LENGTH = 0x3D50", "NOINIT (rw)  : ORIGIN = 0x01C7C100, LENGTH = 0x1F00"),
    ])
    edit("fm1-base/device/unity.c", [("#define HALF_FRAMES APP_BLOCK ", "#define HALF_FRAMES (2u * APP_BLOCK) ")])
    edit("fm1-base/device/main_fm1.c", [
        ("#define REND_FRAMES HALF_FRAMES             /* app_render's frames per call */\n"
         "static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));\n",
         '#include "fm1_slot_bsp.h"                   /* one of several firmwares in the flash (DRONE\'s tools/slot_fikhs.py) */\n'
         "#define REND_FRAMES APP_BLOCK               /* app_render's frames per call: twice a half */\n"
         "#define abuf FM1_SLOT_ABUF_P                /* the audio buffer where every one of them has it */\n"
         '_Static_assert(HALF_FRAMES == FM1_SLOT_HALF_FRAMES, "slots: the audio half is 256 frames in every firmware");\n'
         "static volatile uint32_t slot_fade;         /* the way out: 0 open, else the halves since it began to close */\n"),
        ("    us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;\n#ifdef APP_OVERLOAD",
         FADE + "    us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;\n#ifdef APP_OVERLOAD"),
        ("static void audio_init(void)\n{\n    uint32_t i;\n",
         "static void audio_init(void)\n{\n    uint32_t i;\n"
         "    if (fm1_slot_warm_take() == (uint32_t)(uintptr_t)abuf) {   /* handed over warm: the DMA already reads our buffer */\n"
         "        fm1_slot_rejoin(isr_alnk0, 3);\n        return;\n    }\n"),
        ("static void fm1_main(void)\n{", PICK + "static void fm1_main(void)\n{"),
        ("        if (fm1_ms - last_frame >= 16u) {           /* ~60 frames/s at most; input in between */",
         "        if (slot_pick())                            /* the list of the firmwares in the flash has the screen */\n"
         "            continue;\n"
         "        if (fm1_ms - last_frame >= 16u) {           /* ~60 frames/s at most; input in between */"),
    ])
    edit("fm1-base/device/main_fm1.c", [("sizeof abuf / sizeof abuf[0]", "(2u * HALF_WORDS)")], every=True)
    env = dict(os.environ, X0X_FONTSET="terminus")
    out = run(sys.executable, "fm1-base/tools/build.py", ".", cwd=DIR, env=env)
    notes = [x for x in out.splitlines() if x.lstrip().startswith(("ok", "FAIL", "parts"))]
    img = (DIR / "build" / "fikhs.bin").read_bytes()
    if len(img) > room:
        raise SystemExit(f"slot_fikhs: image {len(img)} B, the slot has {room} B")
    if img[:4] != bytes.fromhex("04818000"):
        raise SystemExit("slot_fikhs: the image does not begin with the entry stub")
    return img, notes


if __name__ == "__main__":
    img, notes = build(1, [0, 0x28000], ["DR`NE", "FIKH-S"])
    print("\n".join(notes))
    print(f"fikhs: {len(img)} B")
