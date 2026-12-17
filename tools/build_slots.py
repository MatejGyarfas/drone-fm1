#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A trial: two firmwares in one FM-1, each linked to run from its own place in the app area (firmware/hal/fm1_slot.h).

  tools/build_slots.py

Builds DRONE twice (slot 0 at the app's usual place, slot 1 256 KiB above it), puts both into one app image and
packs it as build/drone-slots.fwsc. HOME held 1.5 s in either wakes the other: a chip reset, nothing is written.
The two say "V 1.1 A" and "V 1.1 B" on their first screen. Nothing of the ordinary build (build/drone.*) is touched.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build  # noqa: E402
import fm1pkg_make  # noqa: E402

STEP = 0x20000                      # a slot: 128 KiB here (fm1_slot.h FM1_SLOT_STEP)
COUNT = 3
NAMES = ["DR`NE A", "DR`NE B", "DR`NE C"]    # the list HOME shows (` is the circled O)


def main():
    fm1pkg_make.set_board("fm1")
    ota = build.build_loader()
    app = bytearray()
    for n in range(COUNT):
        room = STEP if n < COUNT - 1 else fm1pkg_make.APP_SLOT - n * STEP
        build.OUT = build.SRC / "build" / "slots" / f"s{n}"
        build.OUT.mkdir(parents=True, exist_ok=True)
        xip = build.APP_XIP + n * STEP
        img, syms, dis, rt = build.build_app(xip=xip, slot=room, ver="1.1 " + "ABCD"[n],
                                             defs=[f"-DSLOT_N={n}", f"-DSLOT_COUNT={COUNT}", f"-DFM1_SLOT_STEP={STEP:#x}u",
                                                   "-DSLOT_NAMES=" + ",".join(f'"{x}"' for x in NAMES)])
        errors, notes = build.check(img, syms, dis, rt, xip=xip, slot=room)
        for x in notes:
            print(f"  ok    slot {n}:", x)
        for x in errors:
            print(f"  FAIL  slot {n}:", x)
        if errors:
            raise SystemExit("build_slots: checks failed")
        app += b"\xff" * (n * STEP - len(app)) + img
    out = build.SRC / "build" / "drone-slots.fwsc"
    out.write_bytes(fm1pkg_make.ufw(fm1pkg_make.flash_image(bytes(app), fm1pkg_make.KEY), ota, build.PRODUCT))
    print(f"package  {out}  {out.stat().st_size} B, {COUNT} slots, identity {build.PRODUCT}")


if __name__ == "__main__":
    main()
