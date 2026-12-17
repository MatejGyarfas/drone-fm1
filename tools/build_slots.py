#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Several firmwares in one FM-1, each linked to run from its own place in the app area (firmware/hal/fm1_slot.h).

  tools/build_slots.py

Builds DRONE for the app area's start and FIKH-S (tools/slot_fikhs.py: swtdr34mz's, taken and changed in scratch/)
above it, puts both into one app image and packs it as build/drone-slots.fwsc. In either, HOME held half a second
shows the list, PRESETS moves through it, letting HOME go wakes the one chosen: no reset, nothing written, and the
audio out is handed over running. Nothing of the ordinary build (build/drone.*) is touched.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build  # noqa: E402
import fm1pkg_make  # noqa: E402
import slot_fikhs  # noqa: E402

# what is in the flash: (which, the name the list shows, where it begins in the app area). ` is DRONE's circled O
SLOTS = [("drone", "DR`NE", 0x00000), ("fikhs", "FIKH-S", 0x28000)]


def main():
    fm1pkg_make.set_board("fm1")
    ota = build.build_loader()
    offs = [o for _, _, o in SLOTS]
    names = [x for _, x, _ in SLOTS]
    app = bytearray()
    for n, (kind, name, off) in enumerate(SLOTS):
        room = (offs[n + 1] if n + 1 < len(SLOTS) else fm1pkg_make.APP_SLOT) - off
        if kind == "drone":
            build.OUT = build.SRC / "build" / "slots" / f"s{n}"
            build.OUT.mkdir(parents=True, exist_ok=True)
            xip = build.APP_XIP + off
            img, syms, dis, rt = build.build_app(xip=xip, slot=room, ver="1.1",
                                                 defs=[f"-DSLOT_N={n}", f"-DSLOT_COUNT={len(SLOTS)}",
                                                       "-DFM1_SLOT_OFFS=" + ",".join(f"{o:#x}u" for o in offs),
                                                       "-DSLOT_NAMES=" + ",".join(f'"{x}"' for x in names)])
            errors, notes = build.check(img, syms, dis, rt, xip=xip, slot=room)
        else:
            img, notes = slot_fikhs.build(n, offs, names)
            errors = [x for x in notes if x.lstrip().startswith("FAIL")]
            notes = [x.strip()[2:].strip() for x in notes if x.lstrip().startswith("ok")]
        for x in notes:
            print(f"  ok    {name}:", x)
        for x in errors:
            print(f"  FAIL  {name}:", x)
        if errors:
            raise SystemExit("build_slots: checks failed")
        if len(img) > room:
            raise SystemExit(f"build_slots: {name}: image {len(img)} B, its place has {room} B")
        app += b"\xff" * (off - len(app)) + img
    out = build.SRC / "build" / "drone-slots.fwsc"
    out.write_bytes(fm1pkg_make.ufw(fm1pkg_make.flash_image(bytes(app), fm1pkg_make.KEY), ota, build.PRODUCT))
    print(f"package  {out}  {out.stat().st_size} B: " + ", ".join(f"{x} at {o:#x}" for _, x, o in SLOTS)
          + f"; identity {build.PRODUCT}")


if __name__ == "__main__":
    main()
