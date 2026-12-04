"""V1_C4R (Claude Opus 5.5, 2026-11-30): build the GPL-compatible Super FX and Cx4 cores of the RELEASE SNES image from
the verbatim FBNeo copies in core/lakesnes-luap0rt/fbn/upstream/ (FBNeo src/burn/drv/snes, commit 4c48c7eb, MIT; the
Super FX derived from ares, ISC -- see fbn/FBNEO_SNES_LICENSE.txt, fbn/ARES_LICENSE.txt, fbn/PROVENANCE.txt).
Every edit is listed here, asserted to match exactly once, and marked "LUAp0rt" in the output:
  gsu.c   = gsu.cpp: the GSU's S-CPU IRQ goes through the shared chip IRQ line of chips_rel.c (LakeSnes has no
            separate superfxIrq field; luaport_chip_irq ORs in the PPU's line-IRQ itself, as FBNeo's code did)
  cx4.c   = cx4.cpp: (1) the Cx4 data ROM is the table FBNeo's cx4_init computes, precomputed on the PC by
            tools/gen_cx4_rom.c from the SAME formulas (the console runtime has no libm; FBNeo's own hash check is kept);
            (2) the Cx4 IRQ goes through the same shared line
  gsu.h, gsu_ops.h, gsu_table.h, cx4.h: unchanged copies
The FBNeo-only header burnint.h is replaced by fbn/burnint.h (project stand-in: types, logging off).
usage: make_fbn.py <fbn dir> <cx4 table header from gen_cx4_rom>"""
import hashlib, os, sys

D, TABLE = sys.argv[1], sys.argv[2]
U = os.path.join(D, "upstream")
rd = lambda n: open(os.path.join(U, n), encoding="latin1", newline="").read()


def once(s, old, new, what):
    assert s.count(old) == 1, f"{what}: anchor found {s.count(old)} times"
    return s.replace(old, new)


g = rd("gsu.cpp")
g = once(g, """	if (gsu.cpu_irq_line) {
		gsu.in_irq = 1;
		gsu_snes->superfxIrq = true;
		cpu_setIrq(true);
	} else if (gsu.in_irq) {
		gsu.in_irq = 0;
		gsu_snes->superfxIrq = false;
		if (!gsu_snes->inIrq) cpu_setIrq(false);	// keep a pending SNES line-IRQ
	}""", """	// LUAp0rt: the shared S-CPU IRQ line of chips_rel.c (it keeps a pending SNES line-IRQ, as the code here did)
	if (gsu.cpu_irq_line) {
		gsu.in_irq = 1;
		luaport_chip_irq(1, 1);
	} else if (gsu.in_irq) {
		gsu.in_irq = 0;
		luaport_chip_irq(1, 0);
	}""", "gsu irq forward")
g = once(g, "	if (gsu_snes) gsu_snes->superfxIrq = false;\n",
         "	if (gsu_snes) luaport_chip_irq(1, 0);   // LUAp0rt: the shared chip IRQ line\n", "gsu power irq clear")
g = once(g, '#include "gsu.h"\n', '#include "gsu.h"\n\nvoid luaport_chip_irq(int source, int set);   // LUAp0rt: chips_rel.c\n', "gsu include")

c = rd("cx4.cpp")
start = c.index("	double pi = atan(1) * 4;")
end = c.index("	// test validity of generated rom")
c = c[:start] + """	// LUAp0rt: the table below is what the loops that stood here compute (tools/gen_cx4_rom.c runs them on the PC;
	// the console runtime has no libm). FBNeo's own validity check follows, unchanged.
	for (int i = 0; i < 0x400; i++) cx4.rom[i] = luaport_cx4_rom[i];
""" + c[end:]
c = once(c, '		bprintf(PRINT_ERROR, _T("CX4 rom generation failed (bad hash, %I64x)\\n"), hash);',
         '		printf("SNES CHIPS: Cx4 data ROM table failed its check (sum %08x%08x)\\n", (unsigned)(hash >> 32), (unsigned)hash);   // LUAp0rt',
         "cx4 hash message")
c = once(c, """				cpu_setIrq(false);
				set_I(0);""", """				luaport_chip_irq(2, 0);   // LUAp0rt: the shared chip IRQ line
				set_I(0);""", "cx4 irq ack")
c = once(c, """				set_I(1);
				cpu_setIrq(true);""", """				set_I(1);
				luaport_chip_irq(2, 1);   // LUAp0rt: the shared chip IRQ line""", "cx4 irq raise")
c = once(c, '#include "cx4.h"\n', '#include "cx4.h"\n#include "cx4_rom_table.h"   // LUAp0rt\n\nvoid luaport_chip_irq(int source, int set);   // LUAp0rt: chips_rel.c\n'
         'typedef struct Stack Stack;   // LUAp0rt: compiled as C, where a struct tag is not a type name\ntypedef struct CX4 CX4;\n', "cx4 include")

for name, text in (("gsu.c", g), ("cx4.c", c)):
    open(os.path.join(D, name), "w", encoding="latin1", newline="").write(text)
for name in ("gsu.h", "gsu_ops.h", "gsu_table.h", "cx4.h"):
    open(os.path.join(D, name), "w", encoding="latin1", newline="").write(rd(name))
open(os.path.join(D, "cx4_rom_table.h"), "w").write(open(TABLE).read())
for n in ("gsu.c", "cx4.c", "gsu.h", "gsu_ops.h", "gsu_table.h", "cx4.h", "cx4_rom_table.h"):
    print("%-16s %s" % (n, hashlib.sha256(open(os.path.join(D, n), "rb").read()).hexdigest()[:16]))
