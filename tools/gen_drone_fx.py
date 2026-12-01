#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Writes the tables of firmware/src/drone_fx.h (between the GENERATED marks): python3 tools/gen_drone_fx.py"""
import math, pathlib

FS2 = 22050.0
AP_BRANCHES = 1653 + 2038 + 1913 + 1663          # the four loop allpasses
T60 = [1.5 * (90 / 1.5) ** (i / 15) for i in range(16)] + [180, 360, 720, 1500, 3600]
NSIZE = 8
DEL1 = [round(3411 * (14741 / 3411) ** (i / (NSIZE - 1))) for i in range(NSIZE)]
DEL2 = [round(4782 * (16300 / 4782) ** (i / (NSIZE - 1))) for i in range(NSIZE)]
FREEZE = 32764

def arr(decl, v):
    lines, line = [], decl + " = {"
    for i, x in enumerate(v):
        t = str(x) + (", " if i < len(v) - 1 else "};")
        if len(line) + len(t) > 116:
            lines.append(line.rstrip()); line = "    "
        line += t
    lines.append(line)
    return "\n".join(lines) + "\n"

out = []
ns = len(T60) + 2
out.append("#define FX_NSPACE %du\n#define FX_NSIZE %du\n" % (ns, NSIZE))
out.append(arr("static const uint16_t FX_T60_DS[FX_NSPACE]", [0] + [round(t * 10) for t in T60] + [65535]))
krt_rows, gin_rows, loop_ms = [], [], []
for s in range(NSIZE):
    half = (AP_BRANCHES + DEL1[s] + DEL2[s]) / 2 / FS2
    loop_ms.append(round(2000 * half))
    k = [0] + [round(32768 * 10 ** (-3 * half / t)) for t in T60] + [FREEZE]
    g = [0] + [min(32767, round(32768 * math.sqrt(1 - (x / 32768) ** 2))) for x in k[1:-1]] + [0]
    krt_rows.append(k); gin_rows.append(g)
def arr2(name, rows):
    body = ",\n".join("    {" + ", ".join(map(str, r)) + "}" for r in rows)
    return "static const uint16_t %s[FX_NSIZE][FX_NSPACE] = {\n%s};\n" % (name, body)
out.append(arr2("FX_KRT", krt_rows)); out.append(arr2("FX_GIN", gin_rows))
out.append(arr("static const uint16_t FX_DAMPS[FX_NSPACE]", [26000] * 17 + [27500, 29000, 30500, 31500, 32300, 32767]))
out.append(arr("static const uint16_t FX_WET[FX_NSPACE]", [0] + [round(16384 * (0.25 + 0.5 * i / 15)) for i in range(16)] + [14000, 16000, 18000, 20000, 22000, 22000]))
out.append(arr("static const uint16_t FX_DRY[FX_NSPACE]", [32767] + [32768 - round(i * 8192 / 16) for i in range(1, 17)] + [23500, 22500, 21000, 19500, 18000, 16384]))
out.append(arr("static const uint16_t FX_LEN1[FX_NSIZE]", DEL1)); out.append(arr("static const uint16_t FX_LEN2[FX_NSIZE]", DEL2))
out.append(arr("static const uint16_t FX_LOOP_MS[FX_NSIZE]", loop_ms))
fc = [0] + [12000 * (80 / 12000) ** (i / 14) for i in range(15)]
out.append("#define FX_NDARK 16u\n")
out.append(arr("static const uint16_t FX_DARK_HZ[FX_NDARK]", [round(f) for f in fc]))
out.append(arr("static const uint16_t FX_DARK_C[FX_NDARK]", [32767] + [round(32768 * (1 - math.exp(-2 * math.pi * f / 44100))) for f in fc[1:]]))

p = pathlib.Path(__file__).resolve().parent.parent / "firmware/src/drone_fx.h"
s = p.read_text()
a, b = s.index("/* GENERATED >>> */"), s.index("/* <<< GENERATED */")
p.write_text(s[:a] + "/* GENERATED >>> */\n" + "".join(out) + s[b:])
print("loop ms", loop_ms, "del1", DEL1, "del2", DEL2)
