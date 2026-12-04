/* V1_C4R (Claude Opus 5.5, 2026-11-30): precompute the Cx4 data-ROM table exactly as FBNeo's cx4_init computes it
 * (FBNeo src/burn/drv/snes/cx4.cpp, "(c) 2023 dink, License: MIT"; the loops below are copied from it unchanged), and
 * check it with FBNeo's own validity hash. Runs on the PC (glibc libm); prints the C header fbn/cx4_rom_table.h.
 * The values are mathematical tables (reciprocal, square root, sine, arcsine, tangent, cosine), not a chip dump. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

int main(void)
{
	uint32_t rom[0x400];
	double pi = atan(1) * 4;

	for (int i = 0; i < 0x100; i++) {
		rom[0x000 + i] = (i == 0) ? 0xffffff : (0x800000 / i);
		rom[0x100 + i] = 0x100000 * sqrt(i);
	}
	for (int i = 0; i < 0x80; i++) {
		rom[0x200 + i] = 0x1000000 * sin(((i * 90.0) / 128.0) * pi / 180.0);
		rom[0x280 + i] = 0x800000 / (90.0 * pi / 180.0) * asin(i / 128.0);
		rom[0x300 + i] = 0x10000 * (tan(((i * 90.0) / 128.0) * pi / 180.0) + 0.00000001); // 0x340 needs a little push
		rom[0x380 + i] = (i == 0) ? 0xffffff : (0x1000000 * cos(((double)(i * 90.0) / 128.0) * pi / 180.0));
	}
	int64_t hash = 0;
	for (int i = 0; i < 0x400; i++) hash += rom[i];
	if (hash != 0x169c91535LL) { fprintf(stderr, "Cx4 table hash %llx != 169c91535\n", (long long)hash); return 1; }
	printf("/* LUAp0rt V1_C4R: the Cx4 data-ROM table computed by FBNeo's cx4_init formulas (MIT, dink), precomputed on the PC\n"
	       " * by tools/gen_cx4_rom.c because the console runtime has no libm. Sum 0x169c91535 (FBNeo's check). Generated. */\n"
	       "static const uint32_t luaport_cx4_rom[0x400] = {\n");
	for (int i = 0; i < 0x400; i++) printf("%s0x%06x,%s", (i % 8) ? " " : "\t", rom[i], (i % 8 == 7) ? "\n" : "");
	printf("};\n");
	return 0;
}
