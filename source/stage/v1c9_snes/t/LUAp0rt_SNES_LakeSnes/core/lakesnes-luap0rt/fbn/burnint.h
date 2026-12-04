/* LUAp0rt V1_C4R stand-in for FBNeo's burnint.h (project code, Claude Opus 5.5, 2026-11-30): only the integer types and
 * the log macro that fbn/gsu.c and fbn/cx4.c use. FBNeo's debug log is switched OFF here: its Cx4 core logs every cache
 * fill and DMA, which would flood the console's log. */
#ifndef LUAPORT_FBN_BURNINT_H
#define LUAPORT_FBN_BURNINT_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef uint8_t  UINT8;  typedef int8_t  INT8;
typedef uint16_t UINT16; typedef int16_t INT16;
typedef uint32_t UINT32; typedef int32_t INT32;
typedef uint64_t UINT64; typedef int64_t INT64;
#define _T(x) x
#define PRINT_ERROR 1
#define bprintf(...) ((void)0)
#endif
